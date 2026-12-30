#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mgeps2/disc_stream.h"

/*
 * Leitor falso em memoria: arquivos por coordenada, com falhas
 * programaveis e log de chamadas para conferir ordem e offsets.
 * Nenhum I/O real, igual ao contrato do modulo.
 */
#define FAKE_MAX_FILES 80
#define FAKE_MAX_LOG 1024

typedef struct {
    int cx;
    int cz;
    int lod;
    uint32_t size;
    int failures_left;      /* chamadas que ainda vao falhar */
    uint32_t fail_from;     /* so falha em offset >= este */
} fake_file;

typedef struct {
    int cx;
    int cz;
    uint32_t offset;
    uint32_t requested;
    int32_t result;
} fake_call;

typedef struct {
    fake_file files[FAKE_MAX_FILES];
    int file_count;
    uint32_t max_per_call;  /* 0 = sem limite (leitura curta forcada) */
    fake_call log[FAKE_MAX_LOG];
    int log_count;
    int ready_cx[FAKE_MAX_FILES];
    int ready_cz[FAKE_MAX_FILES];
    int ready_count;
    int released_cx[FAKE_MAX_FILES];
    int released_state[FAKE_MAX_FILES];
    int released_count;
} fake_disc;

static void fake_add(fake_disc *fake, int cx, int cz, int lod,
                     uint32_t size)
{
    fake_file *file = &fake->files[fake->file_count++];
    memset(file, 0, sizeof(*file));
    file->cx = cx;
    file->cz = cz;
    file->lod = lod;
    file->size = size;
}

static fake_file *fake_find(fake_disc *fake, int cx, int cz, int lod)
{
    int i;
    for (i = 0; i < fake->file_count; i++) {
        if (fake->files[i].cx == cx && fake->files[i].cz == cz &&
            fake->files[i].lod == lod) {
            return &fake->files[i];
        }
    }
    return NULL;
}

static int32_t fake_read(void *user, const mge_disc_read_info *info,
                         uint32_t offset, uint32_t max_bytes)
{
    fake_disc *fake = (fake_disc *)user;
    fake_file *file = fake_find(fake, info->cx, info->cz, info->lod);
    fake_call *call = &fake->log[fake->log_count++];
    uint32_t amount;

    call->cx = info->cx;
    call->cz = info->cz;
    call->offset = offset;
    call->requested = max_bytes;
    if (file == NULL) {
        call->result = -1;
        return -1;
    }
    if (file->failures_left > 0 && offset >= file->fail_from) {
        file->failures_left--;
        call->result = -1;
        return -1;
    }
    if (offset >= file->size) {
        call->result = 0;
        return 0;
    }
    amount = file->size - offset;
    if (amount > max_bytes) {
        amount = max_bytes;
    }
    if (fake->max_per_call > 0 && amount > fake->max_per_call) {
        amount = fake->max_per_call;
    }
    call->result = (int32_t)amount;
    return (int32_t)amount;
}

static void fake_ready(void *user, const mge_disc_read_info *info,
                       uint32_t bytes_loaded)
{
    fake_disc *fake = (fake_disc *)user;
    (void)bytes_loaded;
    fake->ready_cx[fake->ready_count] = info->cx;
    fake->ready_cz[fake->ready_count] = info->cz;
    fake->ready_count++;
}

static void fake_release(void *user, const mge_disc_read_info *info,
                         mge_disc_stream_state old_state)
{
    fake_disc *fake = (fake_disc *)user;
    fake->released_cx[fake->released_count] = info->cx;
    fake->released_state[fake->released_count] = (int)old_state;
    fake->released_count++;
}

static mge_vec3 vec(float x, float z)
{
    mge_vec3 v;
    v.x = x;
    v.y = 0.0f;
    v.z = z;
    return v;
}

/* Streamer de teste: chunk de 10 m, orcamento folgado, sem teto
 * residente e retry ja no frame seguinte, salvo ajuste do teste. */
static void make_stream(mge_disc_stream *stream, fake_disc *fake,
                        mge_disc_stream_config *config)
{
    memset(fake, 0, sizeof(*fake));
    mge_disc_stream_config_default(config, fake_read);
    config->user = fake;
    config->on_ready = fake_ready;
    config->on_release = fake_release;
    config->chunk_size = 10.0f;
    config->frame_budget_bytes = 100000;
    config->retry_delay_frames = 0;
    config->resident_budget_bytes = 0;
    assert(mge_disc_stream_init(stream, config));
}

static void test_names_and_grid(void)
{
    char name[MGE_DISC_STREAM_NAME_MAX];
    mge_disc_stream_config config;
    uint32_t index = 12345;
    mge_disc_stream stream;
    fake_disc fake;
    const mge_disc_stream_entry *entry;

    assert(mge_disc_stream_name_for_index(0, name, sizeof(name)));
    assert(strcmp(name, "CHUNK000.MGC") == 0);
    assert(mge_disc_stream_name_for_index(42, name, sizeof(name)));
    assert(strcmp(name, "CHUNK042.MGC") == 0);
    assert(mge_disc_stream_name_for_index(999, name, sizeof(name)));
    assert(strcmp(name, "CHUNK999.MGC") == 0);
    assert(!mge_disc_stream_name_for_index(1000, name, sizeof(name)));
    assert(!mge_disc_stream_name_for_index(1, name, 12));
    assert(!mge_disc_stream_name_for_index(1, NULL, sizeof(name)));

    /* Grade 10x10 com origem (-2,-1): detalhe 0..99, simples 100..199. */
    mge_disc_stream_config_default(&config, fake_read);
    config.grid_origin_x = -2;
    config.grid_origin_z = -1;
    config.grid_width = 10;
    config.grid_height = 10;
    assert(mge_disc_stream_index_for_coords(&config, -2, -1,
                                            MGE_LOD_DETAIL, &index));
    assert(index == 0);
    assert(mge_disc_stream_index_for_coords(&config, -1, -1,
                                            MGE_LOD_DETAIL, &index));
    assert(index == 1);
    assert(mge_disc_stream_index_for_coords(&config, -2, 0,
                                            MGE_LOD_DETAIL, &index));
    assert(index == 10);
    assert(mge_disc_stream_index_for_coords(&config, -2, -1,
                                            MGE_LOD_SIMPLE, &index));
    assert(index == 100);
    assert(!mge_disc_stream_index_for_coords(&config, -3, -1,
                                             MGE_LOD_DETAIL, &index));
    assert(!mge_disc_stream_index_for_coords(&config, 8, -1,
                                             MGE_LOD_DETAIL, &index));

    /* Grade grande demais para CHUNKxxx: indice > 999 fica fora. */
    config.grid_origin_x = 0;
    config.grid_origin_z = 0;
    config.grid_width = 40;
    config.grid_height = 40;
    assert(mge_disc_stream_index_for_coords(&config, 39, 24,
                                            MGE_LOD_DETAIL, &index));
    assert(index == 999);
    assert(!mge_disc_stream_index_for_coords(&config, 0, 25,
                                             MGE_LOD_DETAIL, &index));
    assert(!mge_disc_stream_index_for_coords(&config, 39, 39,
                                             MGE_LOD_SIMPLE, &index));

    /* Pedido na grade nomeada carrega o nome; fora dela, recusa. */
    make_stream(&stream, &fake, &config);
    config.grid_origin_x = -2;
    config.grid_origin_z = -1;
    config.grid_width = 10;
    config.grid_height = 10;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 10);
    fake_add(&fake, 0, 0, MGE_LOD_SIMPLE, 10);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry != NULL && strcmp(entry->name, "CHUNK012.MGC") == 0);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_SIMPLE, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_SIMPLE);
    assert(entry != NULL && strcmp(entry->name, "CHUNK112.MGC") == 0);
    assert(mge_disc_stream_request(&stream, 50, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_OUT_OF_GRID);
    assert(stream.count == 2);
}

static void test_priority_order_distance_and_direction(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    mge_vec3 viewer = vec(5.0f, 5.0f); /* centro do chunk (0,0) */

    /* Sem movimento: o mais perto termina primeiro. */
    make_stream(&stream, &fake, &config);
    fake_add(&fake, 5, 0, MGE_LOD_DETAIL, 10);
    fake_add(&fake, 1, 0, MGE_LOD_DETAIL, 10);
    fake_add(&fake, 3, 0, MGE_LOD_DETAIL, 10);
    assert(mge_disc_stream_request(&stream, 5, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 3, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, viewer, vec(0.0f, 0.0f)) == 30);
    assert(fake.ready_count == 3);
    assert(fake.ready_cx[0] == 1 && fake.ready_cx[1] == 3 &&
           fake.ready_cx[2] == 5);
    assert(mge_disc_stream_count_state(&stream, MGE_DISC_READY) == 3);

    /* Com movimento +X: frente > perto atras > lado > longe atras. */
    make_stream(&stream, &fake, &config);
    fake_add(&fake, 3, 0, MGE_LOD_DETAIL, 10);   /* frente, 30 m */
    fake_add(&fake, -1, 0, MGE_LOD_DETAIL, 10);  /* atras, 10 m */
    fake_add(&fake, 0, 3, MGE_LOD_DETAIL, 10);   /* lado, 30 m */
    fake_add(&fake, -3, 0, MGE_LOD_DETAIL, 10);  /* atras, 30 m */
    assert(mge_disc_stream_request(&stream, -3, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 0, 3, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, -1, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 3, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, viewer, vec(10.0f, 0.0f)) == 40);
    assert(fake.ready_count == 4);
    assert(fake.ready_cx[0] == 3 && fake.ready_cz[0] == 0);
    assert(fake.ready_cx[1] == -1 && fake.ready_cz[1] == 0);
    assert(fake.ready_cx[2] == 0 && fake.ready_cz[2] == 3);
    assert(fake.ready_cx[3] == -3 && fake.ready_cz[3] == 0);

    /* Prioridade pura: equidistantes, frente < lado < tras. */
    assert(mge_disc_stream_priority(10.0f, 2.0f, 3, 0, viewer,
                                    vec(10.0f, 0.0f)) <
           mge_disc_stream_priority(10.0f, 2.0f, 0, 3, viewer,
                                    vec(10.0f, 0.0f)));
    assert(mge_disc_stream_priority(10.0f, 2.0f, 0, 3, viewer,
                                    vec(10.0f, 0.0f)) <
           mge_disc_stream_priority(10.0f, 2.0f, -3, 0, viewer,
                                    vec(10.0f, 0.0f)));
}

static void test_frame_budget_and_slices(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    const mge_disc_stream_entry *entry;

    /* Orcamento de 100/frame: A(250) leva 3 frames, e a sobra do
     * terceiro ja comeca B no mesmo frame. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 250);
    fake_add(&fake, 1, 0, MGE_LOD_DETAIL, 250);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 250) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL, 250) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_LOADING && entry->bytes_done == 100);
    entry = mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_QUEUED && entry->bytes_done == 0);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY && entry->bytes_done == 250);
    entry = mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_LOADING && entry->bytes_done == 50);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY);
    assert(stream.bytes_read_total == 500 && stream.completed == 2);
    assert(stream.resident_bytes == 500);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);

    /* Fatia maxima + teto de chamadas travam callback pingando. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 1000;
    config.max_slice_bytes = 10;
    config.max_read_calls_per_frame = 3;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 1000);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 1000) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 30);
    assert(fake.log_count == 3 && fake.log[0].requested == 10);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 30);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->bytes_done == 60);

    /* Leitura curta do callback: chama de novo ate fechar. */
    make_stream(&stream, &fake, &config);
    config.max_read_calls_per_frame = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake.max_per_call = 7;
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 50);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 50) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    assert(fake.log_count == 8); /* 7*7 + 1 */
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY);
}

static void test_retry_backoff_and_error(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    const mge_disc_stream_entry *entry;
    int calls_before;

    /* Falha 2x com espera base de 2 frames (backoff 2, depois 4). */
    make_stream(&stream, &fake, &config);
    config.retry_delay_frames = 2;
    config.max_retries = 3;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 50);
    fake.files[0].failures_left = 2;
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 50) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_QUEUED && entry->attempts == 1);
    calls_before = fake.log_count;
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(fake.log_count == calls_before); /* ainda esperando */
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->attempts == 2);
    calls_before = fake.log_count;
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(fake.log_count == calls_before);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY && entry->attempts == 2);
    assert(stream.retries == 2 && stream.completed == 1 &&
           stream.failed == 0);

    /* Retries esgotados: ERROR, pedido repetido nao fura o limite,
     * retry manual reenfileira do zero. */
    make_stream(&stream, &fake, &config);
    config.max_retries = 2;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 50);
    fake.files[0].failures_left = 99;
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 50) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_ERROR && entry->attempts == 3);
    assert(stream.failed == 1 && fake.log_count == 3);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 50) ==
           MGE_DISC_REQ_ERROR_STATE);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(fake.log_count == 3); /* nao tentou de novo sozinho */
    fake.files[0].failures_left = 0;
    assert(mge_disc_stream_retry(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY && entry->attempts == 0);
    assert(!mge_disc_stream_retry(&stream, 0, 0, MGE_LOD_DETAIL));

    /* Falha no meio: retry recomeca do offset 0. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 300);
    fake.files[0].failures_left = 1;
    fake.files[0].fail_from = 100;
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 300) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_QUEUED && entry->bytes_done == 0);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY);
    assert(fake.log_count == 5);
    assert(fake.log[0].offset == 0 && fake.log[1].offset == 100 &&
           fake.log[1].result == -1 && fake.log[2].offset == 0 &&
           fake.log[3].offset == 100 && fake.log[4].offset == 200);
    assert(stream.bytes_read_total == 400); /* 100 de retrabalho */
}

static void test_unknown_total_and_truncated(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    const mge_disc_stream_entry *entry;

    /* Tamanho desconhecido: EOF do callback fecha o chunk. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 250);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 0) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    /* Duplicado ensina o tamanho; fecha sem precisar do EOF. */
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 250) ==
           MGE_DISC_REQ_DUPLICATE);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY && entry->total_bytes == 250);
    assert(fake.log_count == 3);

    /* Sem ensinar: le 100+100+50 e o EOF confirma. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 250);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 0) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY && entry->total_bytes == 250);

    /* Arquivo menor que o esperado: truncado conta como erro. */
    make_stream(&stream, &fake, &config);
    config.max_retries = 0;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 100);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 300) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_ERROR);
    assert(stream.failed == 1 && stream.completed == 0);
}

static void test_preemption(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    const mge_disc_stream_entry *entry;

    /* Sem margem: o ativo longe termina antes do perto que chegou. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 10, 0, MGE_LOD_DETAIL, 300);
    fake_add(&fake, 1, 0, MGE_LOD_DETAIL, 50);
    assert(mge_disc_stream_request(&stream, 10, 0, MGE_LOD_DETAIL, 300) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL, 50) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_QUEUED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 10, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    assert(fake.ready_cx[0] == 10 && fake.ready_cx[1] == 1);

    /* Com margem: o perto assume, o longe pausa e retoma do offset. */
    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    config.preempt_margin = 5000.0f;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 10, 0, MGE_LOD_DETAIL, 300);
    fake_add(&fake, 1, 0, MGE_LOD_DETAIL, 50);
    assert(mge_disc_stream_request(&stream, 10, 0, MGE_LOD_DETAIL, 300) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL, 50) ==
           MGE_DISC_REQ_ACCEPTED);
    /* 50 do perto (pronto) + 50 retomando o longe no mesmo frame. */
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    entry = mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY);
    entry = mge_disc_stream_find(&stream, 10, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_LOADING && entry->bytes_done == 150);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 50);
    entry = mge_disc_stream_find(&stream, 10, 0, MGE_LOD_DETAIL);
    assert(entry->state == MGE_DISC_READY);
    /* Offsets do longe: 0, 100 (pausa), 150, 250 -- sem recomecar. */
    assert(fake.log[0].cx == 10 && fake.log[0].offset == 0);
    assert(fake.log[2].cx == 10 && fake.log[2].offset == 100);
    assert(fake.log[3].cx == 10 && fake.log[3].offset == 150);
    assert(fake.log[4].cx == 10 && fake.log[4].offset == 250);
}

static void test_eviction_pin_and_full(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    int i;

    /* Teto residente: entra C, sai o LRU nao fixado (B, pois A foi
     * tocado). on_release avisa quem saiu. */
    make_stream(&stream, &fake, &config);
    config.resident_budget_bytes = 250;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 100);
    fake_add(&fake, 1, 0, MGE_LOD_DETAIL, 100);
    fake_add(&fake, 2, 0, MGE_LOD_DETAIL, 100);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 100) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL, 100) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 200);
    assert(stream.resident_bytes == 200);
    assert(mge_disc_stream_touch(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(mge_disc_stream_request(&stream, 2, 0, MGE_LOD_DETAIL, 100) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL) != NULL);
    assert(mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL) == NULL);
    assert(mge_disc_stream_find(&stream, 2, 0, MGE_LOD_DETAIL) != NULL);
    assert(stream.resident_bytes == 200 && stream.evictions == 1);
    assert(fake.released_count == 1 && fake.released_cx[0] == 1 &&
           fake.released_state[0] == MGE_DISC_READY);

    /* Fixado nao evicta nem sendo o LRU: sai o proximo. */
    make_stream(&stream, &fake, &config);
    config.resident_budget_bytes = 250;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 100);
    fake_add(&fake, 1, 0, MGE_LOD_DETAIL, 100);
    fake_add(&fake, 2, 0, MGE_LOD_DETAIL, 100);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 100) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL, 100) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 200);
    assert(mge_disc_stream_pin(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(mge_disc_stream_request(&stream, 2, 0, MGE_LOD_DETAIL, 100) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL) != NULL);
    assert(mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL) == NULL);
    assert(mge_disc_stream_unpin(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(mge_disc_stream_unpin(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL)->pin_count ==
           0);

    /* Slots cheios: pedido novo expulsa LRU pronto nao fixado;
     * tudo fixado ou na fila, o pedido e FULL. */
    make_stream(&stream, &fake, &config);
    config.max_read_calls_per_frame = 1000;
    assert(mge_disc_stream_init(&stream, &config));
    for (i = 0; i < MGE_DISC_STREAM_MAX; i++) {
        fake_add(&fake, i, 0, MGE_LOD_DETAIL, 1);
        assert(mge_disc_stream_request(&stream, i, 0, MGE_LOD_DETAIL, 1) ==
               MGE_DISC_REQ_ACCEPTED);
    }
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) ==
           MGE_DISC_STREAM_MAX);
    assert(mge_disc_stream_count_state(&stream, MGE_DISC_READY) ==
           MGE_DISC_STREAM_MAX);
    assert(mge_disc_stream_pin(&stream, 0, 0, MGE_LOD_DETAIL));
    fake_add(&fake, 64, 0, MGE_LOD_DETAIL, 1);
    assert(mge_disc_stream_request(&stream, 64, 0, MGE_LOD_DETAIL, 1) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_find(&stream, 0, 0, MGE_LOD_DETAIL) != NULL);
    assert(mge_disc_stream_find(&stream, 1, 0, MGE_LOD_DETAIL) == NULL);
    for (i = 0; i <= 64; i++) {
        if (i != 1) {
            assert(mge_disc_stream_pin(&stream, i, 0, MGE_LOD_DETAIL));
        }
    }
    fake_add(&fake, 65, 0, MGE_LOD_DETAIL, 1);
    assert(mge_disc_stream_request(&stream, 65, 0, MGE_LOD_DETAIL, 1) ==
           MGE_DISC_REQ_FULL);
    assert(stream.count == MGE_DISC_STREAM_MAX);
}

static void test_forget_duplicate_and_invalid(void)
{
    mge_disc_stream stream;
    fake_disc fake;
    mge_disc_stream_config config;
    int calls_before;

    make_stream(&stream, &fake, &config);
    config.frame_budget_bytes = 100;
    assert(mge_disc_stream_init(&stream, &config));
    fake_add(&fake, 0, 0, MGE_LOD_DETAIL, 300);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 300) ==
           MGE_DISC_REQ_ACCEPTED);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 300) ==
           MGE_DISC_REQ_DUPLICATE);
    assert(stream.count == 1 && stream.requests_duplicate == 1);
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_HIDDEN, 300) ==
           MGE_DISC_REQ_INVALID);
    assert(mge_disc_stream_request(&stream, 1, 0, MGE_LOD_DETAIL,
                                   MGE_CHUNK_MAX_BYTES + 1) ==
           MGE_DISC_REQ_INVALID);

    /* Forget no meio da leitura cancela e avisa on_release. */
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 100);
    assert(mge_disc_stream_forget(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(!mge_disc_stream_forget(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(stream.count == 0 && stream.evictions == 0);
    assert(fake.released_count == 1 &&
           fake.released_state[0] == MGE_DISC_LOADING);
    calls_before = fake.log_count;
    assert(mge_disc_stream_pump(&stream, vec(5, 5), vec(0, 0)) == 0);
    assert(fake.log_count == calls_before);
    assert(!mge_disc_stream_touch(&stream, 0, 0, MGE_LOD_DETAIL));
    assert(!mge_disc_stream_pin(&stream, 0, 0, MGE_LOD_DETAIL));

    /* Pump com observador nao finito nao anda nem le. */
    assert(mge_disc_stream_pump(&stream, vec(NAN, 5), vec(0, 0)) == -1);
    assert(mge_disc_stream_pump(NULL, vec(5, 5), vec(0, 0)) == -1);

    /* Configs invalidas nao inicializam e falham com seguranca. */
    mge_disc_stream_config_default(&config, NULL);
    assert(!mge_disc_stream_init(&stream, &config));
    assert(mge_disc_stream_request(&stream, 0, 0, MGE_LOD_DETAIL, 10) ==
           MGE_DISC_REQ_INVALID);
    mge_disc_stream_config_default(&config, fake_read);
    config.frame_budget_bytes = 0;
    assert(!mge_disc_stream_init(&stream, &config));
    mge_disc_stream_config_default(&config, fake_read);
    config.chunk_size = 0.0f;
    assert(!mge_disc_stream_init(&stream, &config));
    mge_disc_stream_config_default(&config, fake_read);
    config.max_retries = -1;
    assert(!mge_disc_stream_init(&stream, &config));
    assert(!mge_disc_stream_init(&stream, NULL));
    assert(!mge_disc_stream_init(NULL, &config));

    /* Troca de orcamento em runtime. */
    make_stream(&stream, &fake, &config);
    assert(mge_disc_stream_set_frame_budget(&stream, 12345));
    assert(stream.config.frame_budget_bytes == 12345);
    assert(!mge_disc_stream_set_frame_budget(&stream, 0));
}

int main(void)
{
    test_names_and_grid();
    test_priority_order_distance_and_direction();
    test_frame_budget_and_slices();
    test_retry_backoff_and_error();
    test_unknown_total_and_truncated();
    test_preemption();
    test_eviction_pin_and_full();
    test_forget_duplicate_and_invalid();
    printf("test_disc_stream: OK\n");
    return 0;
}
