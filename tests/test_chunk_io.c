#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/chunk_io.h"

/*
 * Testes do formato de chunk, perfis de midia e simulador de leitura.
 * Sem argumento: roda a bateria de asserts.
 * Com um caminho: desserializa esse arquivo (ex.: gerado pelo
 * tools/chunk_tool.py) e imprime o resumo, provando que C e Python
 * falam o mesmo layout.
 */

static const mge_chunk_vertex sample_vertices[4] = {
    { { -1.0f, 0.0f, -1.0f }, { 0.0f, 1.0f, 0.0f }, 0.0f, 0.0f },
    { { 1.0f, 0.5f, -1.0f }, { 0.0f, 1.0f, 0.0f }, 1.0f, 0.0f },
    { { -1.0f, 0.25f, 1.0f }, { 0.0f, 1.0f, 0.0f }, 0.0f, 1.0f },
    { { 1.0f, 1.0f, 1.0f }, { 0.0f, 1.0f, 0.0f }, 1.0f, 1.0f }
};
static const uint32_t sample_indices[6] = { 0, 2, 1, 1, 2, 3 };
static const mge_aabb sample_colliders[2] = {
    { { -1.0f, 0.0f, -1.0f }, { 1.0f, 2.0f, 1.0f } },
    { { 3.0f, 0.0f, 3.0f }, { 4.0f, 1.5f, 5.0f } }
};

static mge_chunk_source sample_source(void)
{
    mge_chunk_source source;
    memset(&source, 0, sizeof(source));
    source.coord_x = -3;
    source.coord_z = 7;
    source.flags = MGE_CHUNK_FLAG_STATIC;
    source.vertex_count = 4;
    source.index_count = 6;
    source.collider_count = 2;
    source.vertices = sample_vertices;
    source.indices = sample_indices;
    source.colliders = sample_colliders;
    return source;
}

/* Serializa a amostra e devolve o tamanho; buffer de 4096 chega. */
static size_t serialize_sample(uint8_t *buffer, size_t capacity)
{
    mge_chunk_source source = sample_source();
    size_t written = 0;
    assert(mge_chunk_serialize(&source, buffer, capacity, &written) ==
           MGE_CHUNK_OK);
    assert(written == MGE_CHUNK_HEADER_BYTES + 4u * MGE_CHUNK_VERTEX_BYTES +
                          6u * MGE_CHUNK_INDEX_BYTES +
                          2u * MGE_CHUNK_COLLIDER_BYTES);
    return written;
}

static void test_round_trip(void)
{
    uint8_t buffer[4096];
    size_t written = serialize_sample(buffer, sizeof(buffer));
    mge_chunk_vertex vertices[4];
    uint32_t indices[6];
    mge_aabb colliders[2];
    mge_chunk_target target;
    uint32_t expected_size = 0;
    int i;

    /* Magic e tamanho conferem com o layout documentado. */
    assert(buffer[0] == 'M' && buffer[1] == 'G' && buffer[2] == 'C' &&
           buffer[3] == 'K');
    assert(mge_chunk_serialized_size(4, 6, 2, &expected_size) ==
           MGE_CHUNK_OK);
    assert(expected_size == written);

    memset(&target, 0, sizeof(target));
    target.vertices = vertices;
    target.vertex_capacity = 4;
    target.indices = indices;
    target.index_capacity = 6;
    target.colliders = colliders;
    target.collider_capacity = 2;

    assert(mge_chunk_deserialize(buffer, written, &target) == MGE_CHUNK_OK);
    assert(target.coord_x == -3 && target.coord_z == 7);
    assert(target.flags == MGE_CHUNK_FLAG_STATIC);
    assert(target.vertex_count == 4 && target.index_count == 6 &&
           target.collider_count == 2);
    for (i = 0; i < 4; i++) {
        /* Floats voltam bit a bit: igualdade exata e o certo aqui. */
        assert(vertices[i].position.x == sample_vertices[i].position.x);
        assert(vertices[i].position.y == sample_vertices[i].position.y);
        assert(vertices[i].position.z == sample_vertices[i].position.z);
        assert(vertices[i].normal.y == sample_vertices[i].normal.y);
        assert(vertices[i].u == sample_vertices[i].u);
        assert(vertices[i].v == sample_vertices[i].v);
    }
    for (i = 0; i < 6; i++) {
        assert(indices[i] == sample_indices[i]);
    }
    assert(colliders[0].min.x == -1.0f && colliders[0].max.y == 2.0f);
    assert(colliders[1].min.z == 3.0f && colliders[1].max.z == 5.0f);
    printf("round-trip ok (%u bytes)\n", (unsigned int)written);
}

static mge_chunk_target empty_target(mge_chunk_vertex *vertices,
                                     uint32_t *indices, mge_aabb *colliders)
{
    mge_chunk_target target;
    memset(&target, 0, sizeof(target));
    target.vertices = vertices;
    target.vertex_capacity = 4;
    target.indices = indices;
    target.index_capacity = 6;
    target.colliders = colliders;
    target.collider_capacity = 2;
    return target;
}

static void test_corruption_detected(void)
{
    uint8_t buffer[4096];
    size_t written = serialize_sample(buffer, sizeof(buffer));
    mge_chunk_vertex vertices[4];
    uint32_t indices[6];
    mge_aabb colliders[2];
    mge_chunk_target target = empty_target(vertices, indices, colliders);

    /* Um byte virado no payload: checksum tem que pegar. */
    buffer[MGE_CHUNK_HEADER_BYTES + 5] ^= 0xFFu;
    assert(mge_chunk_deserialize(buffer, written, &target) ==
           MGE_CHUNK_ERR_CHECKSUM);
    buffer[MGE_CHUNK_HEADER_BYTES + 5] ^= 0xFFu; /* desfaz */

    /* Um byte virado no header (coordenada) tambem. */
    buffer[8] ^= 0x01u;
    assert(mge_chunk_deserialize(buffer, written, &target) ==
           MGE_CHUNK_ERR_CHECKSUM);
    buffer[8] ^= 0x01u;

    /* Magic errado nem chega no checksum. */
    buffer[0] = 'X';
    assert(mge_chunk_deserialize(buffer, written, &target) ==
           MGE_CHUNK_ERR_MAGIC);
    buffer[0] = 'M';

    /* E o original continua valido depois de tudo. */
    assert(mge_chunk_deserialize(buffer, written, &target) == MGE_CHUNK_OK);
    printf("corrupcao detectada ok\n");
}

/* Recalcula o checksum no lugar, para isolar a checagem de versao. */
static void fix_checksum(uint8_t *buffer, size_t size)
{
    uint32_t checksum;
    memset(buffer + 32, 0, 4);
    checksum = mge_chunk_checksum(buffer, size);
    buffer[32] = (uint8_t)(checksum & 0xFFu);
    buffer[33] = (uint8_t)((checksum >> 8) & 0xFFu);
    buffer[34] = (uint8_t)((checksum >> 16) & 0xFFu);
    buffer[35] = (uint8_t)((checksum >> 24) & 0xFFu);
}

static void test_wrong_version_rejected(void)
{
    uint8_t buffer[4096];
    size_t written = serialize_sample(buffer, sizeof(buffer));
    mge_chunk_vertex vertices[4];
    uint32_t indices[6];
    mge_aabb colliders[2];
    mge_chunk_target target = empty_target(vertices, indices, colliders);

    /* Versao futura com checksum valido: rejeita pela versao. */
    buffer[4] = 99;
    buffer[5] = 0;
    fix_checksum(buffer, written);
    assert(mge_chunk_deserialize(buffer, written, &target) ==
           MGE_CHUNK_ERR_VERSION);
    printf("versao errada rejeitada ok\n");
}

static void test_short_buffer_rejected(void)
{
    uint8_t buffer[4096];
    size_t written = serialize_sample(buffer, sizeof(buffer));
    mge_chunk_vertex vertices[4];
    uint32_t indices[6];
    mge_aabb colliders[2];
    mge_chunk_target target = empty_target(vertices, indices, colliders);
    mge_chunk_source source = sample_source();
    size_t out_written = 123;

    /* Um byte a menos que o declarado: truncado. */
    assert(mge_chunk_deserialize(buffer, written - 1, &target) ==
           MGE_CHUNK_ERR_TRUNCATED);
    /* Menor que o header: truncado tambem. */
    assert(mge_chunk_deserialize(buffer, 10, &target) ==
           MGE_CHUNK_ERR_TRUNCATED);
    /* Um byte a mais: lixo depois do chunk. */
    buffer[written] = 0;
    assert(mge_chunk_deserialize(buffer, written + 1, &target) ==
           MGE_CHUNK_ERR_SIZE);

    /* Capacidade do chamador pequena na escrita e na leitura. */
    assert(mge_chunk_serialize(&source, buffer, written - 1,
                               &out_written) == MGE_CHUNK_ERR_CAPACITY);
    assert(out_written == 0);
    target.vertex_capacity = 3;
    assert(mge_chunk_deserialize(buffer, written, &target) ==
           MGE_CHUNK_ERR_CAPACITY);
    printf("buffer curto rejeitado ok\n");
}

static void test_invalid_counts_rejected(void)
{
    uint32_t size = 0;
    uint8_t buffer[4096];
    mge_chunk_source source = sample_source();
    static const uint32_t bad_indices[3] = { 0, 1, 99 };

    /* Contagens absurdas: overflow antes de qualquer multiplicacao. */
    assert(mge_chunk_serialized_size(0xFFFFFFFFu, 0, 0, &size) ==
           MGE_CHUNK_ERR_OVERFLOW);
    assert(size == 0);
    assert(mge_chunk_serialized_size(MGE_CHUNK_MAX_VERTICES + 1u, 0, 0,
                                     &size) == MGE_CHUNK_ERR_OVERFLOW);
    /* Indice que nao fecha triangulo. */
    assert(mge_chunk_serialized_size(4, 5, 0, &size) == MGE_CHUNK_ERR_COUNT);
    /* Indice fora da faixa de vertices, na serializacao. */
    source.index_count = 3;
    source.indices = bad_indices;
    assert(mge_chunk_serialize(&source, buffer, sizeof(buffer), NULL) ==
           MGE_CHUNK_ERR_COUNT);
    printf("contagens invalidas rejeitadas ok\n");
}

static void test_media_profiles_ordered(void)
{
    const mge_media_profile *usb = mge_media_profile_get(MGE_MEDIA_USB);
    const mge_media_profile *disc = mge_media_profile_get(MGE_MEDIA_DISC);
    const mge_media_profile *hdd = mge_media_profile_get(MGE_MEDIA_HDD);

    assert(usb != NULL && disc != NULL && hdd != NULL);
    assert(strcmp(usb->name, "USB") == 0);
    assert(strcmp(disc->name, "DISCO") == 0);
    assert(strcmp(hdd->name, "HDD") == 0);

    /* USB < DISCO < HDD em tudo que importa para streaming. */
    assert(usb->bytes_per_second < disc->bytes_per_second);
    assert(disc->bytes_per_second < hdd->bytes_per_second);
    assert(usb->detail_radius_m < disc->detail_radius_m);
    assert(disc->detail_radius_m < hdd->detail_radius_m);
    assert(usb->frame_budget_bytes < disc->frame_budget_bytes);
    assert(disc->frame_budget_bytes < hdd->frame_budget_bytes);

    /* Orcamento por frame nao pode passar da vazao de um frame. */
    assert(usb->frame_budget_bytes * 60u <= usb->bytes_per_second);
    assert(disc->frame_budget_bytes * 60u <= disc->bytes_per_second);
    assert(hdd->frame_budget_bytes * 60u <= hdd->bytes_per_second);

    /*
     * DISCO honesto (caminho real do dono): 2,75 MiB/s sustentados,
     * raio de detalhe de 110 m e 32 KiB por frame. Chunk a 60 Hz usa
     * 1,875 MiB/s e sobra margem para audio/FMV e variacao da rede.
     */
    assert(disc->bytes_per_second == 11u * 1024u * 1024u / 4u);
    assert(disc->bytes_per_second >= 5u * 1024u * 1024u / 2u);
    assert(disc->bytes_per_second <= 3u * 1024u * 1024u);
    assert(disc->detail_radius_m == 110.0f);
    assert(disc->frame_budget_bytes == 32u * 1024u);
    assert(disc->frame_budget_bytes * 60u < disc->bytes_per_second);

    assert(mge_media_profile_get((mge_media_kind)99) == NULL);
    assert(mge_media_estimated_seconds(hdd, hdd->bytes_per_second) == 1.0f);
    assert(mge_media_estimated_seconds(usb, usb->bytes_per_second * 2u) ==
           2.0f);
    printf("perfis USB<DISCO<HDD ok (USB %u B/s, DISCO %u B/s, HDD %u B/s)\n",
           usb->bytes_per_second, disc->bytes_per_second,
           hdd->bytes_per_second);
}

static void test_read_simulator(void)
{
    const mge_media_profile *usb = mge_media_profile_get(MGE_MEDIA_USB);
    const mge_media_profile *hdd = mge_media_profile_get(MGE_MEDIA_HDD);
    mge_chunk_read_job job;
    uint32_t total, expected_ticks, ticks;

    /* USB: 20000 bytes a 8192/tick = 3 ticks (8192 + 8192 + 3616). */
    assert(usb->frame_budget_bytes == 8192u);
    assert(mge_media_ticks_for_bytes(usb, 20000u) == 3u);
    assert(mge_chunk_read_start(&job, MGE_MEDIA_USB, 1, 2, 20000u) == 1);
    assert(job.state == MGE_CHUNK_READ_READING);
    assert(job.bytes_read == 0 && job.ticks_elapsed == 0);
    assert(mge_chunk_read_progress_permille(&job) == 0);

    assert(mge_chunk_read_tick(&job) == MGE_CHUNK_READ_READING);
    assert(job.bytes_read == 8192u && job.ticks_elapsed == 1u);
    assert(mge_chunk_read_progress_permille(&job) == 409u);
    assert(mge_chunk_read_tick(&job) == MGE_CHUNK_READ_READING);
    assert(job.bytes_read == 16384u && job.ticks_elapsed == 2u);
    assert(mge_chunk_read_tick(&job) == MGE_CHUNK_READ_DONE);
    assert(job.bytes_read == 20000u && job.ticks_elapsed == 3u);
    assert(mge_chunk_read_progress_permille(&job) == 1000u);

    /* Tick depois do fim nao muda nada. */
    assert(mge_chunk_read_tick(&job) == MGE_CHUNK_READ_DONE);
    assert(job.bytes_read == 20000u && job.ticks_elapsed == 3u);

    /* HDD: mesmo tamanho termina bem antes; ticks batem com a conta. */
    total = 1024u * 1024u;
    expected_ticks = mge_media_ticks_for_bytes(hdd, total);
    assert(expected_ticks == 8u); /* 1 MiB / 128 KiB por tick */
    assert(mge_chunk_read_start(&job, MGE_MEDIA_HDD, -1, -1, total) == 1);
    ticks = 0;
    while (mge_chunk_read_tick(&job) == MGE_CHUNK_READ_READING) {
        ticks++;
        assert(ticks <= expected_ticks);
    }
    assert(job.state == MGE_CHUNK_READ_DONE);
    assert(job.ticks_elapsed == expected_ticks);
    assert(job.bytes_read == total);

    /* Cancelamento congela o job. DISCO le 32 KiB por tick. */
    assert(mge_chunk_read_start(&job, MGE_MEDIA_DISC, 0, 0, 500000u) == 1);
    assert(mge_chunk_read_tick(&job) == MGE_CHUNK_READ_READING);
    assert(job.bytes_read == 32u * 1024u);
    mge_chunk_read_cancel(&job);
    assert(job.state == MGE_CHUNK_READ_CANCELLED);
    assert(mge_chunk_read_tick(&job) == MGE_CHUNK_READ_CANCELLED);
    assert(job.ticks_elapsed == 1u);

    /* Pedido invalido falha na largada. */
    assert(mge_chunk_read_start(&job, MGE_MEDIA_USB, 0, 0, 0u) == 0);
    assert(job.state == MGE_CHUNK_READ_FAILED);
    assert(mge_chunk_read_start(&job, MGE_MEDIA_USB, 0, 0,
                                MGE_CHUNK_MAX_BYTES + 1u) == 0);
    assert(job.state == MGE_CHUNK_READ_FAILED);
    printf("simulador de leitura ok\n");
}

/* Le um arquivo de chunk (ex.: do chunk_tool.py) e valida no C. */
static int check_file(const char *path)
{
    static uint8_t file_buffer[512 * 1024];
    static mge_chunk_vertex vertices[8192];
    static uint32_t indices[32768];
    static mge_aabb colliders[1024];
    mge_chunk_target target;
    mge_chunk_status status;
    FILE *file;
    long file_size;
    size_t read_bytes;

    file = fopen(path, "rb");
    if (file == NULL) {
        printf("erro: nao consegui abrir %s\n", path);
        return 1;
    }
    fseek(file, 0, SEEK_END);
    file_size = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (file_size <= 0 || (size_t)file_size > sizeof(file_buffer)) {
        printf("erro: tamanho fora do suportado neste teste: %ld\n",
               file_size);
        fclose(file);
        return 1;
    }
    read_bytes = fread(file_buffer, 1, (size_t)file_size, file);
    fclose(file);
    if (read_bytes != (size_t)file_size) {
        printf("erro: leitura curta de %s\n", path);
        return 1;
    }

    memset(&target, 0, sizeof(target));
    target.vertices = vertices;
    target.vertex_capacity = 8192;
    target.indices = indices;
    target.index_capacity = 32768;
    target.colliders = colliders;
    target.collider_capacity = 1024;

    status = mge_chunk_deserialize(file_buffer, read_bytes, &target);
    if (status != MGE_CHUNK_OK) {
        printf("arquivo REJEITADO pelo C: %s (%s)\n", path,
               mge_chunk_status_text(status));
        return 1;
    }
    printf("arquivo ok no C: %s\n", path);
    printf("  chunk (%d, %d) flags=0x%08X\n", target.coord_x, target.coord_z,
           target.flags);
    printf("  vertices=%u indices=%u colisores=%u bytes=%u\n",
           target.vertex_count, target.index_count, target.collider_count,
           (unsigned int)read_bytes);
    printf("  primeiro vertice: (%.3f, %.3f, %.3f) uv=(%.3f, %.3f)\n",
           (double)vertices[0].position.x, (double)vertices[0].position.y,
           (double)vertices[0].position.z, (double)vertices[0].u,
           (double)vertices[0].v);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        return check_file(argv[1]);
    }
    test_round_trip();
    test_corruption_detected();
    test_wrong_version_rejected();
    test_short_buffer_rejected();
    test_invalid_counts_rejected();
    test_media_profiles_ordered();
    test_read_simulator();
    printf("MGEPS2 chunk_io: todos os testes passaram\n");
    return 0;
}
