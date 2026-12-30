#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mgeps2/ai.h"
#include "mgeps2/audio.h"
#include "mgeps2/hud.h"
#include "mgeps2/save.h"
#include "mgeps2/script.h"

static int near(float a, float b) { return fabsf(a - b) < 0.001f; }

static void test_audio_mixer(void)
{
    mge_audio_mixer mixer;
    int16_t loud[4] = {30000, 30000, 30000, 30000};
    int16_t quiet[4] = {-30000, -30000, -30000, -30000};
    int16_t tone[2] = {10000, 10000};
    int16_t out[8];
    int i, ch;

    /* Clamp: dois canais no talo somam sem estourar o int16. */
    mge_audio_mixer_init(&mixer);
    assert(mge_audio_play(&mixer, loud, 4, 1.0f, 0.0f, 0) >= 0);
    assert(mge_audio_play(&mixer, loud, 4, 1.0f, 0.0f, 0) >= 0);
    mge_audio_mix(&mixer, out, 4);
    for (i = 0; i < 8; i++) assert(out[i] == 32767);

    mge_audio_mixer_init(&mixer);
    assert(mge_audio_play(&mixer, quiet, 4, 1.0f, 0.0f, 0) >= 0);
    assert(mge_audio_play(&mixer, quiet, 4, 1.0f, 0.0f, 0) >= 0);
    mge_audio_mix(&mixer, out, 4);
    for (i = 0; i < 8; i++) assert(out[i] == -32768);

    /* Pan total para a esquerda zera o canal direito, e vice-versa. */
    mge_audio_mixer_init(&mixer);
    assert(mge_audio_play(&mixer, tone, 2, 1.0f, -1.0f, 0) >= 0);
    mge_audio_mix(&mixer, out, 2);
    assert(out[0] == 10000 && out[1] == 0);
    assert(out[2] == 10000 && out[3] == 0);

    mge_audio_mixer_init(&mixer);
    assert(mge_audio_play(&mixer, tone, 2, 0.5f, 1.0f, 0) >= 0);
    mge_audio_mix(&mixer, out, 2);
    assert(out[0] == 0 && out[1] == 5000);

    /* Canal sem loop desativa no fim; com loop repete. */
    mge_audio_mixer_init(&mixer);
    ch = mge_audio_play(&mixer, tone, 2, 1.0f, 0.0f, 0);
    assert(ch >= 0 && mge_audio_is_active(&mixer, ch));
    assert(mge_audio_mix(&mixer, out, 2) == 0);
    assert(!mge_audio_is_active(&mixer, ch));

    mge_audio_mixer_init(&mixer);
    ch = mge_audio_play(&mixer, tone, 2, 1.0f, 0.0f, 1);
    assert(mge_audio_mix(&mixer, out, 4) == 1);
    assert(mge_audio_is_active(&mixer, ch));
    assert(out[0] == 10000 && out[6] == 10000);

    /* Limite de 16 canais: o 17o e recusado. */
    mge_audio_mixer_init(&mixer);
    for (i = 0; i < MGE_AUDIO_MAX_CHANNELS; i++)
        assert(mge_audio_play(&mixer, tone, 2, 1.0f, 0.0f, 1) == i);
    assert(mge_audio_play(&mixer, tone, 2, 1.0f, 0.0f, 1) == -1);
    printf("audio mixer ok\n");
}

static void test_audio_ring(void)
{
    static mge_audio_ring ring;
    int16_t in[8] = {1, -1, 2, -2, 3, -3, 4, -4};
    int16_t out[12];
    int i;

    mge_audio_ring_init(&ring);
    assert(mge_audio_ring_push(&ring, in, 4) == 4);
    assert(mge_audio_ring_available(&ring) == 4);

    /* Pull maior que o disponivel: silencio no resto + underrun. */
    assert(mge_audio_ring_pull(&ring, out, 6) == 4);
    for (i = 0; i < 8; i++) assert(out[i] == in[i]);
    assert(out[8] == 0 && out[9] == 0 && out[10] == 0 && out[11] == 0);
    assert(ring.underrun_frames == 2);
    assert(ring.underrun_events == 1);
    assert(mge_audio_ring_available(&ring) == 0);

    /* Volta do ring (wrap) mantem a ordem dos quadros. */
    for (i = 0; i < 4; i++) {
        int16_t frame[2] = {(int16_t)(100 + i), (int16_t)(-(100 + i))};
        int16_t got[2];
        assert(mge_audio_ring_push(&ring, frame, 1) == 1);
        assert(mge_audio_ring_pull(&ring, got, 1) == 1);
        assert(got[0] == 100 + i && got[1] == -(100 + i));
    }
    assert(ring.underrun_frames == 2); /* sem underrun novo */
    printf("audio ring ok\n");
}

static void test_save(void)
{
    mge_save_data data, loaded;
    uint8_t bytes[MGE_SAVE_SIZE];
    int size;

    mge_save_init(&data, 3);
    data.position = mge_vec3_make(12.5f, 1.0f, -40.25f);
    data.health = 73;
    data.money = 123456;
    data.progress = 42;
    mge_save_set_mission_flag(&data, 0, 1);
    mge_save_set_mission_flag(&data, 65, 1);
    mge_save_set_mission_flag(&data, 127, 1);
    mge_save_set_mission_flag(&data, 65, 0);
    mge_save_set_mission_flag(&data, 65, 1);

    size = mge_save_serialize(&data, bytes, MGE_SAVE_SIZE);
    assert(size == MGE_SAVE_SIZE);
    memset(&loaded, 0, sizeof(loaded));
    assert(mge_save_deserialize(bytes, size, &loaded) == MGE_SAVE_OK);
    assert(loaded.slot == 3);
    assert(near(loaded.position.x, 12.5f));
    assert(near(loaded.position.y, 1.0f));
    assert(near(loaded.position.z, -40.25f));
    assert(loaded.health == 73);
    assert(loaded.money == 123456);
    assert(loaded.progress == 42);
    assert(mge_save_get_mission_flag(&loaded, 0) == 1);
    assert(mge_save_get_mission_flag(&loaded, 1) == 0);
    assert(mge_save_get_mission_flag(&loaded, 65) == 1);
    assert(mge_save_get_mission_flag(&loaded, 127) == 1);

    /* Corrupcao de um byte do payload: rejeita e nao toca na saida. */
    bytes[24] ^= 0xff;
    loaded.money = -777;
    assert(mge_save_deserialize(bytes, size, &loaded) ==
           MGE_SAVE_ERR_CHECKSUM);
    assert(loaded.money == -777);
    bytes[24] ^= 0xff;

    /* Versao desconhecida e magic errado sao rejeitados. */
    bytes[4] = 99;
    assert(mge_save_deserialize(bytes, size, &loaded) ==
           MGE_SAVE_ERR_VERSION);
    bytes[4] = MGE_SAVE_VERSION;
    bytes[0] = 'X';
    assert(mge_save_deserialize(bytes, size, &loaded) == MGE_SAVE_ERR_MAGIC);
    bytes[0] = 'M';

    /* Truncado e slot invalido tambem. */
    assert(mge_save_deserialize(bytes, size - 1, &loaded) ==
           MGE_SAVE_ERR_SIZE);
    data.slot = MGE_SAVE_MAX_SLOTS;
    assert(mge_save_serialize(&data, bytes, MGE_SAVE_SIZE) ==
           MGE_SAVE_ERR_SLOT);
    printf("save ok\n");
}

static void test_ai_path(void)
{
    static mge_ai_grid grid;
    mge_ai_cell path[128];
    mge_ai_cell start, goal;
    int length = 0, i, z;

    mge_ai_grid_init(&grid, 10, 10, 1.0f, mge_vec3_make(0, 0, 0));
    /* Parede vertical em x=5 com passagem so em z=9. */
    for (z = 0; z < 9; z++) mge_ai_grid_set_blocked(&grid, 5, z, 1);
    start.x = 1; start.z = 5;
    goal.x = 8; goal.z = 5;
    assert(mge_ai_find_path(&grid, start, goal, path, 128, &length) == 1);
    assert(length > 8); /* teve que contornar a parede */
    assert(path[0].x == start.x && path[0].z == start.z);
    assert(path[length - 1].x == goal.x && path[length - 1].z == goal.z);
    for (i = 0; i < length; i++) {
        assert(!mge_ai_grid_is_blocked(&grid, path[i].x, path[i].z));
        if (i > 0) {
            int step = abs(path[i].x - path[i - 1].x) +
                       abs(path[i].z - path[i - 1].z);
            assert(step == 1);
        }
    }

    /* Parede fechando tudo: sem caminho. */
    mge_ai_grid_set_blocked(&grid, 5, 9, 1);
    assert(mge_ai_find_path(&grid, start, goal, path, 128, &length) == 0);
    assert(length == 0);

    /* Destino bloqueado tambem falha. */
    mge_ai_grid_set_blocked(&grid, 5, 9, 0);
    mge_ai_grid_set_blocked(&grid, goal.x, goal.z, 1);
    assert(mge_ai_find_path(&grid, start, goal, path, 128, &length) == 0);
    printf("ai path ok\n");
}

static void test_ai_agent_and_walker(void)
{
    static mge_ai_grid grid;
    mge_ai_cell path[128];
    mge_ai_cell start, goal;
    mge_ai_agent agent;
    mge_ai_walker walker;
    int length = 0, z, ticks;

    mge_ai_grid_init(&grid, 10, 10, 1.0f, mge_vec3_make(0, 0, 0));
    for (z = 0; z < 9; z++) mge_ai_grid_set_blocked(&grid, 5, z, 1);
    start.x = 1; start.z = 5;
    goal.x = 8; goal.z = 5;
    assert(mge_ai_find_path(&grid, start, goal, path, 128, &length) == 1);

    mge_ai_agent_init(&agent, mge_ai_cell_to_world(&grid, start), 3.0f);
    mge_ai_agent_set_path(&agent, &grid, path, length);
    for (ticks = 0; ticks < 1000 && !agent.arrived; ticks++)
        mge_ai_agent_update(&agent, 1.0f / 60.0f);
    assert(agent.arrived);
    assert(near(agent.position.x, 8.5f));
    assert(near(agent.position.z, 5.5f));

    /* Pedestre desvia de uma celula bloqueada no caminho direto. */
    mge_ai_grid_init(&grid, 10, 10, 1.0f, mge_vec3_make(0, 0, 0));
    mge_ai_grid_set_blocked(&grid, 2, 2, 1);
    mge_ai_walker_init(&walker, mge_vec3_make(0.5f, 0, 2.5f),
                       mge_vec3_make(9.5f, 0, 2.5f), 2.0f);
    for (ticks = 0; ticks < 2000 && !walker.arrived; ticks++) {
        mge_ai_cell cell;
        mge_ai_walker_update(&walker, &grid, 1.0f / 60.0f);
        assert(mge_ai_world_to_cell(&grid, walker.position, &cell));
        assert(!mge_ai_grid_is_blocked(&grid, cell.x, cell.z));
    }
    assert(walker.arrived);
    assert(near(walker.position.x, 9.5f));
    printf("ai agent/walker ok\n");
}

typedef struct {
    int total;
    int calls;
} host_state;

/* CALL 7: recebe um valor da pilha, soma no estado e empilha 1. */
static int test_host(void *user, int call_id, mge_script_vm *vm)
{
    host_state *state = (host_state *)user;
    int32_t value;
    if (call_id != 7) return 0;
    if (!mge_script_pop(vm, &value)) return 0;
    state->total += (int)value;
    state->calls++;
    return mge_script_push(vm, 1);
}

static void patch_operand(uint8_t *program, int instruction_offset,
                          int32_t operand)
{
    uint32_t bits = (uint32_t)operand;
    program[instruction_offset + 1] = (uint8_t)(bits & 0xffu);
    program[instruction_offset + 2] = (uint8_t)((bits >> 8) & 0xffu);
    program[instruction_offset + 3] = (uint8_t)((bits >> 16) & 0xffu);
    program[instruction_offset + 4] = (uint8_t)((bits >> 24) & 0xffu);
}

static void test_script(void)
{
    uint8_t program[128];
    int size = 0, loop_at, jz_at, end_at;
    host_state state;
    mge_script_vm vm;
    int32_t top = 0;

    /* Conta 3,2,1 chamando o host a cada volta:
     *   PUSH 3
     * loop: DUP; JZ end; DUP; CALL 7; SUB; JMP loop
     * end: DROP; PUSH 42; WAIT 2; HALT */
    size = mge_script_emit_operand(program, 128, size, MGE_OP_PUSH, 3);
    loop_at = size;
    size = mge_script_emit(program, 128, size, MGE_OP_DUP);
    jz_at = size;
    size = mge_script_emit_operand(program, 128, size, MGE_OP_JZ, 0);
    size = mge_script_emit(program, 128, size, MGE_OP_DUP);
    size = mge_script_emit_operand(program, 128, size, MGE_OP_CALL, 7);
    size = mge_script_emit(program, 128, size, MGE_OP_SUB);
    size = mge_script_emit_operand(program, 128, size, MGE_OP_JMP, loop_at);
    end_at = size;
    patch_operand(program, jz_at, end_at);
    size = mge_script_emit(program, 128, size, MGE_OP_DROP);
    size = mge_script_emit_operand(program, 128, size, MGE_OP_PUSH, 42);
    size = mge_script_emit_operand(program, 128, size, MGE_OP_WAIT, 2);
    size = mge_script_emit(program, 128, size, MGE_OP_HALT);
    assert(size > 0);

    state.total = 0;
    state.calls = 0;
    mge_script_init(&vm, program, size, test_host, &state);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_WAITING);
    assert(state.calls == 3);
    assert(state.total == 3 + 2 + 1);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_WAITING);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_HALTED);
    assert(mge_script_peek(&vm, &top) && top == 42);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_HALTED);

    /* Estado serializado no meio do WAIT retoma em outra VM. */
    {
        uint8_t saved[MGE_SCRIPT_STATE_MAX_SIZE];
        int saved_size;
        mge_script_vm resumed;
        state.total = 0;
        state.calls = 0;
        mge_script_init(&vm, program, size, test_host, &state);
        assert(mge_script_tick(&vm) == MGE_SCRIPT_WAITING);
        saved_size = mge_script_serialize_state(&vm, saved,
                                                MGE_SCRIPT_STATE_MAX_SIZE);
        assert(saved_size > 0);
        mge_script_init(&resumed, program, size, test_host, &state);
        assert(mge_script_deserialize_state(&resumed, saved, saved_size));
        assert(mge_script_tick(&resumed) == MGE_SCRIPT_WAITING);
        assert(mge_script_tick(&resumed) == MGE_SCRIPT_HALTED);
        assert(mge_script_peek(&resumed, &top) && top == 42);
        /* Estado truncado e rejeitado. */
        assert(!mge_script_deserialize_state(&resumed, saved, 4));
    }

    /* CMP e aritmetica basica. */
    size = 0;
    size = mge_script_emit_operand(program, 128, size, MGE_OP_PUSH, 5);
    size = mge_script_emit_operand(program, 128, size, MGE_OP_PUSH, 5);
    size = mge_script_emit(program, 128, size, MGE_OP_CMP);
    size = mge_script_emit_operand(program, 128, size, MGE_OP_PUSH, 10);
    size = mge_script_emit(program, 128, size, MGE_OP_ADD);
    size = mge_script_emit(program, 128, size, MGE_OP_HALT);
    mge_script_init(&vm, program, size, test_host, &state);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_HALTED);
    assert(mge_script_peek(&vm, &top) && top == 10);

    /* Loop infinito nao trava: o limite de passos corta o tick. */
    size = 0;
    size = mge_script_emit_operand(program, 128, size, MGE_OP_JMP, 0);
    mge_script_init(&vm, program, size, test_host, &state);
    mge_script_set_step_limit(&vm, 50);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_RUNNING);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_RUNNING);

    /* Pilha vazia e opcode invalido viram erro, nao crash. */
    size = 0;
    size = mge_script_emit(program, 128, size, MGE_OP_ADD);
    mge_script_init(&vm, program, size, test_host, &state);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_ERROR);
    program[0] = 99;
    mge_script_init(&vm, program, 1, test_host, &state);
    assert(mge_script_tick(&vm) == MGE_SCRIPT_ERROR);
    printf("script ok\n");
}

static void test_hud(void)
{
    mge_hud_layout layout;
    mge_hud_rect background, fill;
    mge_hud_menu menu;
    float x, y;
    mge_vec3 player = mge_vec3_make(0, 0, 0);

    mge_hud_layout_compute(640.0f, 480.0f, &layout);
    assert(layout.health_bar.x >= 0.0f && layout.health_bar.w > 0.0f);
    assert(layout.radar.w == layout.radar.h);
    assert(layout.radar.y + layout.radar.h <= 480.0f);
    assert(layout.money.x + layout.money.w <= 640.0f);

    assert(near(mge_hud_bar_fraction(50.0f, 100.0f), 0.5f));
    assert(near(mge_hud_bar_fraction(150.0f, 100.0f), 1.0f));
    assert(near(mge_hud_bar_fraction(-5.0f, 100.0f), 0.0f));
    assert(near(mge_hud_bar_fraction(10.0f, 0.0f), 0.0f));
    mge_hud_bar_rects(layout.health_bar, 0.5f, &background, &fill);
    assert(near(background.w, layout.health_bar.w));
    assert(near(fill.w, layout.health_bar.w * 0.5f));

    /* Radar: centro (100,100), raio 50, alcance 100 (escala 0.5).
     * Frente (-Z com heading 0) aparece no topo. */
    assert(mge_hud_radar_point(100, 100, 50, player, 0.0f,
                               mge_vec3_make(0, 0, -20), 100, &x, &y) == 0);
    assert(near(x, 100.0f) && near(y, 90.0f));
    /* Direita (+X) aparece a direita; tras (+Z) embaixo. */
    assert(mge_hud_radar_point(100, 100, 50, player, 0.0f,
                               mge_vec3_make(20, 0, 0), 100, &x, &y) == 0);
    assert(near(x, 110.0f) && near(y, 100.0f));
    assert(mge_hud_radar_point(100, 100, 50, player, 0.0f,
                               mge_vec3_make(0, 0, 20), 100, &x, &y) == 0);
    assert(near(x, 100.0f) && near(y, 110.0f));
    /* Longe demais: clamp na borda, ainda no topo. */
    assert(mge_hud_radar_point(100, 100, 50, player, 0.0f,
                               mge_vec3_make(0, 0, -1000), 100, &x, &y) == 1);
    assert(near(x, 100.0f) && near(y, 50.0f));
    /* Clamp diagonal cai sobre a circunferencia. */
    assert(mge_hud_radar_point(100, 100, 50, player, 0.0f,
                               mge_vec3_make(1000, 0, -1000), 100,
                               &x, &y) == 1);
    assert(near(sqrtf((x - 100) * (x - 100) + (y - 100) * (y - 100)), 50.0f));
    /* Heading pi/2 (olhando +X): alvo em +X vira frente/topo. */
    assert(mge_hud_radar_point(100, 100, 50, player, 1.5707963f,
                               mge_vec3_make(20, 0, 0), 100, &x, &y) == 0);
    assert(near(x, 100.0f) && near(y, 90.0f));

    /* Menu com wrap nas duas pontas. */
    mge_hud_menu_init(&menu);
    assert(mge_hud_menu_select(&menu) == -1);
    assert(mge_hud_menu_current(&menu) == NULL);
    assert(mge_hud_menu_add(&menu, "Continuar") == 0);
    assert(mge_hud_menu_add(&menu, "Opcoes") == 1);
    assert(mge_hud_menu_add(&menu, "Sair") == 2);
    assert(mge_hud_menu_select(&menu) == 0);
    mge_hud_menu_move_up(&menu);
    assert(mge_hud_menu_select(&menu) == 2);
    assert(strcmp(mge_hud_menu_current(&menu), "Sair") == 0);
    mge_hud_menu_move_down(&menu);
    assert(mge_hud_menu_select(&menu) == 0);
    mge_hud_menu_move_down(&menu);
    mge_hud_menu_move_down(&menu);
    assert(mge_hud_menu_select(&menu) == 2);
    mge_hud_menu_move_down(&menu);
    assert(mge_hud_menu_select(&menu) == 0);
    printf("hud ok\n");
}

int main(void)
{
    test_audio_mixer();
    test_audio_ring();
    test_save();
    test_ai_path();
    test_ai_agent_and_walker();
    test_script();
    test_hud();
    printf("test_gameplay: todos os testes passaram\n");
    return 0;
}
