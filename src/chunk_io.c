#include "mgeps2/chunk_io.h"

#include <string.h>

/*
 * Serializacao byte a byte em little-endian: o arquivo e identico no
 * PC (ferramenta) e no PS2, sem depender de padding de struct nem da
 * ordem de bytes da maquina que gravou.
 */

/* Offsets do header (ver layout no chunk_io.h). */
#define OFF_MAGIC 0u
#define OFF_VERSION 4u
#define OFF_HEADER_BYTES 6u
#define OFF_COORD_X 8u
#define OFF_COORD_Z 12u
#define OFF_VERTEX_COUNT 16u
#define OFF_INDEX_COUNT 20u
#define OFF_COLLIDER_COUNT 24u
#define OFF_TOTAL_BYTES 28u
#define OFF_CHECKSUM 32u
#define OFF_FLAGS 36u

static void write_u16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)((value >> 8) & 0xFFu);
}

static void write_u32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)((value >> 8) & 0xFFu);
    dst[2] = (uint8_t)((value >> 16) & 0xFFu);
    dst[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static void write_i32(uint8_t *dst, int32_t value)
{
    write_u32(dst, (uint32_t)value);
}

static void write_f32(uint8_t *dst, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    write_u32(dst, bits);
}

static uint16_t read_u16(const uint8_t *src)
{
    return (uint16_t)((uint16_t)src[0] | ((uint16_t)src[1] << 8));
}

static uint32_t read_u32(const uint8_t *src)
{
    return (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
}

static int32_t read_i32(const uint8_t *src)
{
    return (int32_t)read_u32(src);
}

static float read_f32(const uint8_t *src)
{
    uint32_t bits = read_u32(src);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

/* Float finito: expoente todo 1 e NaN ou infinito. */
static int float_is_finite(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return ((bits >> 23) & 0xFFu) != 0xFFu;
}

static int vec3_is_finite(mge_vec3 v)
{
    return float_is_finite(v.x) && float_is_finite(v.y) &&
           float_is_finite(v.z);
}

uint32_t mge_chunk_checksum(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t hash = 2166136261u; /* base FNV-1a 32 bits */
    size_t i;

    if (bytes == NULL) {
        return 0;
    }
    for (i = 0; i < size; i++) {
        hash ^= (uint32_t)bytes[i];
        hash *= 16777619u; /* primo FNV-1a 32 bits */
    }
    return hash;
}

/*
 * Checksum do arquivo inteiro com o campo de checksum tratado como
 * zero, para nao precisar de duas passadas nem de copia do buffer.
 */
static uint32_t checksum_with_zeroed_field(const uint8_t *data, size_t size)
{
    uint32_t hash = 2166136261u;
    size_t i;

    for (i = 0; i < size; i++) {
        uint8_t byte = data[i];
        if (i >= OFF_CHECKSUM && i < OFF_CHECKSUM + 4u) {
            byte = 0;
        }
        hash ^= (uint32_t)byte;
        hash *= 16777619u;
    }
    return hash;
}

mge_chunk_status mge_chunk_serialized_size(uint32_t vertex_count,
                                           uint32_t index_count,
                                           uint32_t collider_count,
                                           uint32_t *out_bytes)
{
    uint64_t total;

    if (out_bytes == NULL) {
        return MGE_CHUNK_ERR_NULL;
    }
    *out_bytes = 0;

    if (vertex_count > MGE_CHUNK_MAX_VERTICES ||
        index_count > MGE_CHUNK_MAX_INDICES ||
        collider_count > MGE_CHUNK_MAX_COLLIDERS) {
        return MGE_CHUNK_ERR_OVERFLOW;
    }
    if (index_count % 3u != 0u) {
        return MGE_CHUNK_ERR_COUNT; /* so triangulos inteiros */
    }
    if (vertex_count == 0u && index_count != 0u) {
        return MGE_CHUNK_ERR_COUNT; /* indice sem vertice nao existe */
    }

    /* Contagens ja limitadas: a soma em 64 bits nao estoura. */
    total = (uint64_t)MGE_CHUNK_HEADER_BYTES +
            (uint64_t)vertex_count * MGE_CHUNK_VERTEX_BYTES +
            (uint64_t)index_count * MGE_CHUNK_INDEX_BYTES +
            (uint64_t)collider_count * MGE_CHUNK_COLLIDER_BYTES;
    if (total > (uint64_t)MGE_CHUNK_MAX_BYTES) {
        return MGE_CHUNK_ERR_OVERFLOW;
    }

    *out_bytes = (uint32_t)total;
    return MGE_CHUNK_OK;
}

/* Valida o conteudo logico (o mesmo nas duas direcoes). */
static mge_chunk_status validate_content(const mge_chunk_vertex *vertices,
                                         uint32_t vertex_count,
                                         const uint32_t *indices,
                                         uint32_t index_count,
                                         const mge_aabb *colliders,
                                         uint32_t collider_count,
                                         uint32_t flags)
{
    uint32_t i;

    if ((flags & ~MGE_CHUNK_FLAGS_KNOWN) != 0u) {
        return MGE_CHUNK_ERR_COUNT;
    }
    if (vertex_count > 0u && vertices == NULL) {
        return MGE_CHUNK_ERR_NULL;
    }
    if (index_count > 0u && indices == NULL) {
        return MGE_CHUNK_ERR_NULL;
    }
    if (collider_count > 0u && colliders == NULL) {
        return MGE_CHUNK_ERR_NULL;
    }

    for (i = 0; i < vertex_count; i++) {
        if (!vec3_is_finite(vertices[i].position) ||
            !vec3_is_finite(vertices[i].normal) ||
            !float_is_finite(vertices[i].u) ||
            !float_is_finite(vertices[i].v)) {
            return MGE_CHUNK_ERR_DATA;
        }
    }
    for (i = 0; i < index_count; i++) {
        if (indices[i] >= vertex_count) {
            return MGE_CHUNK_ERR_COUNT;
        }
    }
    for (i = 0; i < collider_count; i++) {
        if (!vec3_is_finite(colliders[i].min) ||
            !vec3_is_finite(colliders[i].max) ||
            colliders[i].min.x > colliders[i].max.x ||
            colliders[i].min.y > colliders[i].max.y ||
            colliders[i].min.z > colliders[i].max.z) {
            return MGE_CHUNK_ERR_DATA;
        }
    }
    return MGE_CHUNK_OK;
}

mge_chunk_status mge_chunk_serialize(const mge_chunk_source *source,
                                     uint8_t *out_buffer,
                                     size_t out_capacity,
                                     size_t *out_written)
{
    mge_chunk_status status;
    uint32_t total_bytes = 0;
    uint8_t *cursor;
    uint32_t i;

    if (out_written != NULL) {
        *out_written = 0;
    }
    if (source == NULL || out_buffer == NULL) {
        return MGE_CHUNK_ERR_NULL;
    }

    status = mge_chunk_serialized_size(source->vertex_count,
                                       source->index_count,
                                       source->collider_count,
                                       &total_bytes);
    if (status != MGE_CHUNK_OK) {
        return status;
    }
    if (out_capacity < (size_t)total_bytes) {
        return MGE_CHUNK_ERR_CAPACITY;
    }
    status = validate_content(source->vertices, source->vertex_count,
                              source->indices, source->index_count,
                              source->colliders, source->collider_count,
                              source->flags);
    if (status != MGE_CHUNK_OK) {
        return status;
    }

    /* Header, com checksum zerado ate o fim. */
    memset(out_buffer, 0, MGE_CHUNK_HEADER_BYTES);
    out_buffer[OFF_MAGIC + 0] = (uint8_t)MGE_CHUNK_MAGIC_0;
    out_buffer[OFF_MAGIC + 1] = (uint8_t)MGE_CHUNK_MAGIC_1;
    out_buffer[OFF_MAGIC + 2] = (uint8_t)MGE_CHUNK_MAGIC_2;
    out_buffer[OFF_MAGIC + 3] = (uint8_t)MGE_CHUNK_MAGIC_3;
    write_u16(out_buffer + OFF_VERSION, (uint16_t)MGE_CHUNK_FORMAT_VERSION);
    write_u16(out_buffer + OFF_HEADER_BYTES,
              (uint16_t)MGE_CHUNK_HEADER_BYTES);
    write_i32(out_buffer + OFF_COORD_X, (int32_t)source->coord_x);
    write_i32(out_buffer + OFF_COORD_Z, (int32_t)source->coord_z);
    write_u32(out_buffer + OFF_VERTEX_COUNT, source->vertex_count);
    write_u32(out_buffer + OFF_INDEX_COUNT, source->index_count);
    write_u32(out_buffer + OFF_COLLIDER_COUNT, source->collider_count);
    write_u32(out_buffer + OFF_TOTAL_BYTES, total_bytes);
    write_u32(out_buffer + OFF_FLAGS, source->flags);

    cursor = out_buffer + MGE_CHUNK_HEADER_BYTES;
    for (i = 0; i < source->vertex_count; i++) {
        const mge_chunk_vertex *v = &source->vertices[i];
        write_f32(cursor + 0, v->position.x);
        write_f32(cursor + 4, v->position.y);
        write_f32(cursor + 8, v->position.z);
        write_f32(cursor + 12, v->normal.x);
        write_f32(cursor + 16, v->normal.y);
        write_f32(cursor + 20, v->normal.z);
        write_f32(cursor + 24, v->u);
        write_f32(cursor + 28, v->v);
        cursor += MGE_CHUNK_VERTEX_BYTES;
    }
    for (i = 0; i < source->index_count; i++) {
        write_u32(cursor, source->indices[i]);
        cursor += MGE_CHUNK_INDEX_BYTES;
    }
    for (i = 0; i < source->collider_count; i++) {
        const mge_aabb *box = &source->colliders[i];
        write_f32(cursor + 0, box->min.x);
        write_f32(cursor + 4, box->min.y);
        write_f32(cursor + 8, box->min.z);
        write_f32(cursor + 12, box->max.x);
        write_f32(cursor + 16, box->max.y);
        write_f32(cursor + 20, box->max.z);
        cursor += MGE_CHUNK_COLLIDER_BYTES;
    }

    /* Checksum por ultimo, sobre tudo com o campo ainda zerado. */
    write_u32(out_buffer + OFF_CHECKSUM,
              mge_chunk_checksum(out_buffer, total_bytes));

    if (out_written != NULL) {
        *out_written = (size_t)total_bytes;
    }
    return MGE_CHUNK_OK;
}

mge_chunk_status mge_chunk_deserialize(const uint8_t *data, size_t size,
                                       mge_chunk_target *target)
{
    uint32_t vertex_count, index_count, collider_count;
    uint32_t total_bytes, expected_bytes = 0, flags;
    const uint8_t *cursor;
    mge_chunk_status status;
    uint32_t i;

    if (data == NULL || target == NULL) {
        return MGE_CHUNK_ERR_NULL;
    }
    if (size < (size_t)MGE_CHUNK_HEADER_BYTES) {
        return MGE_CHUNK_ERR_TRUNCATED;
    }
    if (data[OFF_MAGIC + 0] != (uint8_t)MGE_CHUNK_MAGIC_0 ||
        data[OFF_MAGIC + 1] != (uint8_t)MGE_CHUNK_MAGIC_1 ||
        data[OFF_MAGIC + 2] != (uint8_t)MGE_CHUNK_MAGIC_2 ||
        data[OFF_MAGIC + 3] != (uint8_t)MGE_CHUNK_MAGIC_3) {
        return MGE_CHUNK_ERR_MAGIC;
    }
    if (read_u16(data + OFF_VERSION) != (uint16_t)MGE_CHUNK_FORMAT_VERSION ||
        read_u16(data + OFF_HEADER_BYTES) !=
            (uint16_t)MGE_CHUNK_HEADER_BYTES) {
        return MGE_CHUNK_ERR_VERSION;
    }

    vertex_count = read_u32(data + OFF_VERTEX_COUNT);
    index_count = read_u32(data + OFF_INDEX_COUNT);
    collider_count = read_u32(data + OFF_COLLIDER_COUNT);
    total_bytes = read_u32(data + OFF_TOTAL_BYTES);
    flags = read_u32(data + OFF_FLAGS);

    /* Contagens primeiro: limite/overflow antes de confiar no tamanho. */
    status = mge_chunk_serialized_size(vertex_count, index_count,
                                       collider_count, &expected_bytes);
    if (status != MGE_CHUNK_OK) {
        return status;
    }
    if (total_bytes != expected_bytes) {
        return MGE_CHUNK_ERR_SIZE;
    }
    if (size < (size_t)total_bytes) {
        return MGE_CHUNK_ERR_TRUNCATED;
    }
    if (size > (size_t)total_bytes) {
        return MGE_CHUNK_ERR_SIZE; /* lixo depois do chunk */
    }
    if (checksum_with_zeroed_field(data, size) !=
        read_u32(data + OFF_CHECKSUM)) {
        return MGE_CHUNK_ERR_CHECKSUM;
    }
    if ((flags & ~MGE_CHUNK_FLAGS_KNOWN) != 0u) {
        return MGE_CHUNK_ERR_COUNT;
    }
    if (vertex_count > target->vertex_capacity ||
        index_count > target->index_capacity ||
        collider_count > target->collider_capacity) {
        return MGE_CHUNK_ERR_CAPACITY;
    }
    if ((vertex_count > 0u && target->vertices == NULL) ||
        (index_count > 0u && target->indices == NULL) ||
        (collider_count > 0u && target->colliders == NULL)) {
        return MGE_CHUNK_ERR_NULL;
    }

    /*
     * Valida o payload direto do buffer antes de copiar: se algo
     * estiver errado, o destino fica intacto.
     */
    cursor = data + MGE_CHUNK_HEADER_BYTES;
    for (i = 0; i < vertex_count; i++) {
        const uint8_t *v = cursor + (size_t)i * MGE_CHUNK_VERTEX_BYTES;
        int field;
        for (field = 0; field < 8; field++) {
            if (!float_is_finite(read_f32(v + field * 4))) {
                return MGE_CHUNK_ERR_DATA;
            }
        }
    }
    cursor += (size_t)vertex_count * MGE_CHUNK_VERTEX_BYTES;
    for (i = 0; i < index_count; i++) {
        if (read_u32(cursor + (size_t)i * MGE_CHUNK_INDEX_BYTES) >=
            vertex_count) {
            return MGE_CHUNK_ERR_COUNT;
        }
    }
    cursor += (size_t)index_count * MGE_CHUNK_INDEX_BYTES;
    for (i = 0; i < collider_count; i++) {
        const uint8_t *box = cursor + (size_t)i * MGE_CHUNK_COLLIDER_BYTES;
        int axis;
        for (axis = 0; axis < 3; axis++) {
            float lo = read_f32(box + axis * 4);
            float hi = read_f32(box + 12 + axis * 4);
            if (!float_is_finite(lo) || !float_is_finite(hi) || lo > hi) {
                return MGE_CHUNK_ERR_DATA;
            }
        }
    }

    /* Tudo valido: copia para os arrays do chamador. */
    cursor = data + MGE_CHUNK_HEADER_BYTES;
    for (i = 0; i < vertex_count; i++) {
        mge_chunk_vertex *v = &target->vertices[i];
        v->position.x = read_f32(cursor + 0);
        v->position.y = read_f32(cursor + 4);
        v->position.z = read_f32(cursor + 8);
        v->normal.x = read_f32(cursor + 12);
        v->normal.y = read_f32(cursor + 16);
        v->normal.z = read_f32(cursor + 20);
        v->u = read_f32(cursor + 24);
        v->v = read_f32(cursor + 28);
        cursor += MGE_CHUNK_VERTEX_BYTES;
    }
    for (i = 0; i < index_count; i++) {
        target->indices[i] = read_u32(cursor);
        cursor += MGE_CHUNK_INDEX_BYTES;
    }
    for (i = 0; i < collider_count; i++) {
        mge_aabb *box = &target->colliders[i];
        box->min.x = read_f32(cursor + 0);
        box->min.y = read_f32(cursor + 4);
        box->min.z = read_f32(cursor + 8);
        box->max.x = read_f32(cursor + 12);
        box->max.y = read_f32(cursor + 16);
        box->max.z = read_f32(cursor + 20);
        cursor += MGE_CHUNK_COLLIDER_BYTES;
    }

    target->coord_x = (int)read_i32(data + OFF_COORD_X);
    target->coord_z = (int)read_i32(data + OFF_COORD_Z);
    target->flags = flags;
    target->vertex_count = vertex_count;
    target->index_count = index_count;
    target->collider_count = collider_count;
    return MGE_CHUNK_OK;
}

const char *mge_chunk_status_text(mge_chunk_status status)
{
    switch (status) {
    case MGE_CHUNK_OK: return "ok";
    case MGE_CHUNK_ERR_NULL: return "ponteiro nulo";
    case MGE_CHUNK_ERR_MAGIC: return "magic errado";
    case MGE_CHUNK_ERR_VERSION: return "versao nao suportada";
    case MGE_CHUNK_ERR_TRUNCATED: return "buffer truncado";
    case MGE_CHUNK_ERR_SIZE: return "tamanho nao bate";
    case MGE_CHUNK_ERR_CHECKSUM: return "checksum nao bate";
    case MGE_CHUNK_ERR_OVERFLOW: return "contagem acima do limite";
    case MGE_CHUNK_ERR_COUNT: return "contagem ou indice invalido";
    case MGE_CHUNK_ERR_CAPACITY: return "buffer do chamador pequeno";
    case MGE_CHUNK_ERR_DATA: return "dado invalido no payload";
    default: return "erro desconhecido";
    }
}

/*
 * Estimativas conservadoras de midia no PS2. A ordem importa:
 * USB < DISCO < HDD em vazao, raio de detalhe e orcamento por frame.
 * O orcamento por frame fica bem abaixo de bytes_per_second/60 para
 * sobrar CPU para o jogo enquanto o chunk chega.
 *
 * DISCO (ISO via OPL, leitura de cdrom0:) e o alvo do dono, sem share de rede virar device; orcamento conservador e o numero honesto dele e ~2,5 a
 * 3 MB/s sustentados (nao os 5 MB/s otimistas de antes): perfil em
 * 2,75 MiB/s, raio de detalhe de 110 m e 32 KiB por frame. A 60 Hz
 * isso le no maximo 1,875 MiB/s de chunk, sobrando ~0,875 MiB/s do
 * orcamento para audio/FMV e para a rede variar sem travar.
 */
static const mge_media_profile mge_media_profiles[MGE_MEDIA_COUNT] = {
    { "USB", 750u * 1024u, 90.0f, 8u * 1024u },
    { "DISCO", 11u * 1024u * 1024u / 4u, 110.0f, 32u * 1024u },
    { "HDD", 18u * 1024u * 1024u, 260.0f, 128u * 1024u }
};

const mge_media_profile *mge_media_profile_get(mge_media_kind kind)
{
    if (kind < MGE_MEDIA_USB || kind >= MGE_MEDIA_COUNT) {
        return NULL;
    }
    return &mge_media_profiles[kind];
}

float mge_media_estimated_seconds(const mge_media_profile *profile,
                                  uint32_t bytes)
{
    if (profile == NULL || profile->bytes_per_second == 0u) {
        return 0.0f;
    }
    return (float)bytes / (float)profile->bytes_per_second;
}

uint32_t mge_media_ticks_for_bytes(const mge_media_profile *profile,
                                   uint32_t bytes)
{
    if (profile == NULL || profile->frame_budget_bytes == 0u) {
        return 0;
    }
    /* Divisao com teto, sem overflow: bytes <= MGE_CHUNK_MAX_BYTES. */
    return (bytes + profile->frame_budget_bytes - 1u) /
           profile->frame_budget_bytes;
}

int mge_chunk_read_start(mge_chunk_read_job *job, mge_media_kind kind,
                         int coord_x, int coord_z, uint32_t total_bytes)
{
    const mge_media_profile *profile;

    if (job == NULL) {
        return 0;
    }
    memset(job, 0, sizeof(*job));
    job->coord_x = coord_x;
    job->coord_z = coord_z;
    job->total_bytes = total_bytes;
    job->state = MGE_CHUNK_READ_FAILED;

    profile = mge_media_profile_get(kind);
    if (profile == NULL || total_bytes < MGE_CHUNK_HEADER_BYTES ||
        total_bytes > MGE_CHUNK_MAX_BYTES) {
        return 0;
    }

    job->profile = profile;
    job->state = MGE_CHUNK_READ_READING;
    return 1;
}

mge_chunk_read_state mge_chunk_read_tick(mge_chunk_read_job *job)
{
    uint32_t remaining, step;

    if (job == NULL) {
        return MGE_CHUNK_READ_FAILED;
    }
    if (job->state != MGE_CHUNK_READ_READING) {
        return job->state; /* estado final nao anda */
    }

    remaining = job->total_bytes - job->bytes_read;
    step = job->profile->frame_budget_bytes;
    if (step > remaining) {
        step = remaining;
    }
    job->bytes_read += step;
    job->ticks_elapsed++;

    if (job->bytes_read >= job->total_bytes) {
        job->state = MGE_CHUNK_READ_DONE;
    }
    return job->state;
}

void mge_chunk_read_cancel(mge_chunk_read_job *job)
{
    if (job != NULL && job->state == MGE_CHUNK_READ_READING) {
        job->state = MGE_CHUNK_READ_CANCELLED;
    }
}

uint32_t mge_chunk_read_progress_permille(const mge_chunk_read_job *job)
{
    if (job == NULL || job->total_bytes == 0u) {
        return 0;
    }
    /* 64 bits: bytes_read * 1000 pode passar de 32 bits no limite. */
    return (uint32_t)(((uint64_t)job->bytes_read * 1000u) /
                      (uint64_t)job->total_bytes);
}
