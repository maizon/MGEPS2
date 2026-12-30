#include "mgeps2/ai.h"

#include <math.h>

/* Capacidade do heap do A*: ver a prova do limite de insercoes em
 * mge_ai_find_path. */
#define MGE_AI_HEAP_CAPACITY (MGE_AI_GRID_MAX * MGE_AI_GRID_MAX * 4 + 1)

static int clamp_int(int value, int low, int high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

void mge_ai_grid_init(mge_ai_grid *grid, int width, int height,
                      float cell_size, mge_vec3 origin)
{
    if (!grid) return;
    grid->width = clamp_int(width, 1, MGE_AI_GRID_MAX);
    grid->height = clamp_int(height, 1, MGE_AI_GRID_MAX);
    grid->cell_size = cell_size > 0.0f ? cell_size : 1.0f;
    grid->origin = origin;
    mge_ai_grid_clear(grid);
}

void mge_ai_grid_clear(mge_ai_grid *grid)
{
    int i;
    if (!grid) return;
    for (i = 0; i < MGE_AI_GRID_MAX * MGE_AI_GRID_MAX; i++)
        grid->blocked[i] = 0;
}

void mge_ai_grid_set_blocked(mge_ai_grid *grid, int x, int z, int blocked)
{
    if (!grid || x < 0 || z < 0 || x >= grid->width || z >= grid->height)
        return;
    grid->blocked[z * MGE_AI_GRID_MAX + x] = blocked ? 1 : 0;
}

int mge_ai_grid_is_blocked(const mge_ai_grid *grid, int x, int z)
{
    if (!grid || x < 0 || z < 0 || x >= grid->width || z >= grid->height)
        return 1;
    return grid->blocked[z * MGE_AI_GRID_MAX + x] != 0;
}

mge_vec3 mge_ai_cell_to_world(const mge_ai_grid *grid, mge_ai_cell cell)
{
    if (!grid) return mge_vec3_make(0.0f, 0.0f, 0.0f);
    return mge_vec3_make(
        grid->origin.x + ((float)cell.x + 0.5f) * grid->cell_size,
        grid->origin.y,
        grid->origin.z + ((float)cell.z + 0.5f) * grid->cell_size);
}

int mge_ai_world_to_cell(const mge_ai_grid *grid, mge_vec3 point,
                         mge_ai_cell *out_cell)
{
    int x, z;
    if (!grid || !out_cell) return 0;
    x = (int)floorf((point.x - grid->origin.x) / grid->cell_size);
    z = (int)floorf((point.z - grid->origin.z) / grid->cell_size);
    if (x < 0 || z < 0 || x >= grid->width || z >= grid->height) return 0;
    out_cell->x = x;
    out_cell->z = z;
    return 1;
}

static int heuristic(mge_ai_cell a, mge_ai_cell b)
{
    int dx = a.x - b.x;
    int dz = a.z - b.z;
    if (dx < 0) dx = -dx;
    if (dz < 0) dz = -dz;
    return dx + dz;
}

int mge_ai_find_path(const mge_ai_grid *grid, mge_ai_cell start,
                     mge_ai_cell goal, mge_ai_cell *out_path,
                     int out_capacity, int *out_length)
{
    /* Areas de trabalho fixas (sem alocacao, fora da pilha). */
    static int g_score[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
    static int came_from[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
    static uint8_t state[MGE_AI_GRID_MAX * MGE_AI_GRID_MAX];
    /* Ordem fixa de vizinhos: norte, leste, sul, oeste. */
    static const int step_x[4] = {0, 1, 0, -1};
    static const int step_z[4] = {-1, 0, 1, 0};
    int cells, i, start_index, goal_index, found = 0;

    if (out_length) *out_length = 0;
    if (!grid || !out_path || out_capacity <= 0) return 0;
    /* Grade montada na mao fora da faixa do init estouraria as areas
     * fixas abaixo: rejeita em vez de escrever fora. */
    if (grid->width < 1 || grid->width > MGE_AI_GRID_MAX ||
        grid->height < 1 || grid->height > MGE_AI_GRID_MAX)
        return 0;
    if (mge_ai_grid_is_blocked(grid, start.x, start.z) ||
        mge_ai_grid_is_blocked(grid, goal.x, goal.z))
        return 0;

    cells = grid->width * grid->height;
    for (i = 0; i < cells; i++) {
        g_score[i] = -1;
        came_from[i] = -1;
        state[i] = 0; /* 0 nao visto, 1 aberto, 2 fechado */
    }
    start_index = start.z * grid->width + start.x;
    goal_index = goal.z * grid->width + goal.x;
    g_score[start_index] = 0;
    state[start_index] = 1;

    /* Heap binario de abertos (f, indice): sem varrer a grade inteira
     * a cada passo. Entradas velhas sao descartadas ao sair do heap.
     * Capacidade dimensionada pelo limite demonstrado de insercoes:
     * cada celula fecha no maximo uma vez e ao fechar relaxa no
     * maximo 4 vizinhos, mais a insercao inicial, logo nunca ha mais
     * de 4*cells+1 insercoes no total (insercoes duplicadas por
     * melhora de g existem: ver tests/test_audit_p1.c). O tamanho
     * antigo, 2*cells, nao tinha essa garantia. */
    {
        static int heap_index[MGE_AI_HEAP_CAPACITY];
        static int heap_f[MGE_AI_HEAP_CAPACITY];
        int heap_count = 0;

        heap_index[0] = start_index;
        heap_f[0] = heuristic(start, goal);
        heap_count = 1;

        while (heap_count > 0) {
            int best, dir;
            mge_ai_cell current;
            /* Pop do menor (f, indice). */
            best = heap_index[0];
            heap_count--;
            if (heap_count > 0) {
                int pos = 0;
                heap_index[0] = heap_index[heap_count];
                heap_f[0] = heap_f[heap_count];
                for (;;) {
                    int left = pos * 2 + 1, right = left + 1, smallest = pos;
                    if (left < heap_count &&
                        (heap_f[left] < heap_f[smallest] ||
                         (heap_f[left] == heap_f[smallest] &&
                          heap_index[left] < heap_index[smallest])))
                        smallest = left;
                    if (right < heap_count &&
                        (heap_f[right] < heap_f[smallest] ||
                         (heap_f[right] == heap_f[smallest] &&
                          heap_index[right] < heap_index[smallest])))
                        smallest = right;
                    if (smallest == pos) break;
                    {
                        int ti = heap_index[pos], tf = heap_f[pos];
                        heap_index[pos] = heap_index[smallest];
                        heap_f[pos] = heap_f[smallest];
                        heap_index[smallest] = ti;
                        heap_f[smallest] = tf;
                    }
                    pos = smallest;
                }
            }
            if (state[best] == 2) continue;
            if (best == goal_index) {
                found = 1;
                break;
            }
            state[best] = 2;
            current.x = best % grid->width;
            current.z = best / grid->width;
            for (dir = 0; dir < 4; dir++) {
                int nx = current.x + step_x[dir];
                int nz = current.z + step_z[dir];
                int neighbor, tentative, pos;
                mge_ai_cell ncell;
                if (mge_ai_grid_is_blocked(grid, nx, nz)) continue;
                neighbor = nz * grid->width + nx;
                if (state[neighbor] == 2) continue;
                tentative = g_score[best] + 1;
                if (state[neighbor] == 1 && tentative >= g_score[neighbor])
                    continue;
                g_score[neighbor] = tentative;
                came_from[neighbor] = best;
                state[neighbor] = 1;
                ncell.x = nx;
                ncell.z = nz;
                /* Inalcancavel pela prova de capacidade acima; se um
                 * dia a logica mudar, nunca escreve fora do heap
                 * (a celula fica aberta sem entrada e a busca pode
                 * falhar, mas a memoria fica intacta). */
                if (heap_count >= MGE_AI_HEAP_CAPACITY) continue;
                pos = heap_count++;
                heap_index[pos] = neighbor;
                heap_f[pos] = tentative + heuristic(ncell, goal);
                while (pos > 0) {
                    int parent = (pos - 1) / 2;
                    if (heap_f[pos] > heap_f[parent] ||
                        (heap_f[pos] == heap_f[parent] &&
                         heap_index[pos] >= heap_index[parent]))
                        break;
                    {
                        int ti = heap_index[pos], tf = heap_f[pos];
                        heap_index[pos] = heap_index[parent];
                        heap_f[pos] = heap_f[parent];
                        heap_index[parent] = ti;
                        heap_f[parent] = tf;
                    }
                    pos = parent;
                }
            }
        }
    }

    if (!found) return 0;

    /* Reconstroi de goal ate start contando o tamanho primeiro. */
    {
        int length = 0, index = goal_index, pos;
        while (index >= 0) {
            length++;
            if (index == start_index) break;
            index = came_from[index];
        }
        if (out_length) *out_length = length;
        if (length > out_capacity) return 0;
        index = goal_index;
        for (pos = length - 1; pos >= 0; pos--) {
            out_path[pos].x = index % grid->width;
            out_path[pos].z = index / grid->width;
            index = came_from[index];
        }
    }
    return 1;
}

void mge_ai_agent_init(mge_ai_agent *agent, mge_vec3 position, float speed)
{
    if (!agent) return;
    agent->position = position;
    agent->speed = speed > 0.0f ? speed : 0.0f;
    agent->grid = 0;
    agent->path = 0;
    agent->path_length = 0;
    agent->path_index = 0;
    agent->arrived = 1;
}

void mge_ai_agent_set_path(mge_ai_agent *agent, const mge_ai_grid *grid,
                           const mge_ai_cell *path, int path_length)
{
    if (!agent) return;
    agent->grid = grid;
    agent->path = path;
    agent->path_length = (grid && path && path_length > 0) ? path_length : 0;
    agent->path_index = 0;
    agent->arrived = agent->path_length == 0;
    /* Pula a primeira celula se ja estiver (quase) no centro dela. */
    if (!agent->arrived) {
        mge_vec3 center = mge_ai_cell_to_world(grid, path[0]);
        float dx = center.x - agent->position.x;
        float dz = center.z - agent->position.z;
        if (dx * dx + dz * dz < 0.0001f) agent->path_index = 1;
        if (agent->path_index >= agent->path_length) agent->arrived = 1;
    }
}

int mge_ai_agent_update(mge_ai_agent *agent, float dt)
{
    float budget;
    if (!agent) return 1;
    if (agent->arrived || !agent->grid || !agent->path) {
        agent->arrived = 1;
        return 1;
    }
    budget = agent->speed * (dt > 0.0f ? dt : 0.0f);
    while (budget > 0.0f && agent->path_index < agent->path_length) {
        mge_vec3 target =
            mge_ai_cell_to_world(agent->grid, agent->path[agent->path_index]);
        float dx = target.x - agent->position.x;
        float dz = target.z - agent->position.z;
        float distance = sqrtf(dx * dx + dz * dz);
        if (distance <= budget) {
            agent->position.x = target.x;
            agent->position.z = target.z;
            budget -= distance;
            agent->path_index++;
        } else {
            agent->position.x += dx / distance * budget;
            agent->position.z += dz / distance * budget;
            budget = 0.0f;
        }
    }
    if (agent->path_index >= agent->path_length) agent->arrived = 1;
    return agent->arrived;
}

void mge_ai_walker_init(mge_ai_walker *walker, mge_vec3 position,
                        mge_vec3 target, float speed)
{
    if (!walker) return;
    walker->position = position;
    walker->target = target;
    walker->speed = speed > 0.0f ? speed : 0.0f;
    walker->arrived = 0;
}

void mge_ai_walker_set_target(mge_ai_walker *walker, mge_vec3 target)
{
    if (!walker) return;
    walker->target = target;
    walker->arrived = 0;
}

/* 1 se o ponto esta dentro de celula livre (ou nao ha grade). */
static int point_free(const mge_ai_grid *grid, mge_vec3 point)
{
    mge_ai_cell cell;
    if (!grid) return 1;
    if (!mge_ai_world_to_cell(grid, point, &cell)) return 0;
    return !mge_ai_grid_is_blocked(grid, cell.x, cell.z);
}

int mge_ai_walker_update(mge_ai_walker *walker, const mge_ai_grid *grid,
                         float dt)
{
    float dx, dz, distance, step;
    float dir_x, dir_z;
    int attempt;
    if (!walker) return 1;
    if (walker->arrived) return 1;

    dx = walker->target.x - walker->position.x;
    dz = walker->target.z - walker->position.z;
    distance = sqrtf(dx * dx + dz * dz);
    step = walker->speed * (dt > 0.0f ? dt : 0.0f);
    if (distance <= step || distance < 0.0001f) {
        walker->position.x = walker->target.x;
        walker->position.z = walker->target.z;
        walker->arrived = 1;
        return 1;
    }
    if (step <= 0.0f) return 0;
    dir_x = dx / distance;
    dir_z = dz / distance;

    /* Tentativas em ordem fixa: direto, esquerda, direita.
     * Esquerda de (x,z) vista de cima e (z,-x); direita e (-z,x). */
    for (attempt = 0; attempt < 3; attempt++) {
        float try_x = dir_x, try_z = dir_z;
        mge_vec3 next;
        if (attempt == 1) {
            try_x = dir_z;
            try_z = -dir_x;
        } else if (attempt == 2) {
            try_x = -dir_z;
            try_z = dir_x;
        }
        next = walker->position;
        next.x += try_x * step;
        next.z += try_z * step;
        /* Olha um pouco alem do passo para nao encostar na parede. */
        {
            mge_vec3 ahead = walker->position;
            ahead.x += try_x * (step + 0.25f);
            ahead.z += try_z * (step + 0.25f);
            if (!point_free(grid, next) || !point_free(grid, ahead))
                continue;
        }
        walker->position = next;
        return 0;
    }
    return 0; /* cercado: fica parado neste tick */
}

/* --- Desvio de obstaculos dinamicos (steering) ----------------------- */

/* Horizonte da previsao, em segundos. */
#define MGE_AI_STEER_HORIZON 2.0f

/* Folga minima prevista de uma velocidade candidata: menor
 * (distancia - raio efetivo) contra todos os obstaculos ao longo do
 * horizonte, com a posicao do obstaculo antecipada pela velocidade
 * dele. O movimento relativo e linear, entao a distancia minima e
 * exata (instante de maior aproximacao limitado ao horizonte), sem
 * amostragem que pudesse perder o ponto mais perto entre amostras
 * quando o obstaculo e rapido. Negativa = a candidata entra no
 * raio+folga. */
static float steer_min_clearance(mge_vec3 position, mge_vec3 velocity,
                                 float agent_radius, float clearance,
                                 const mge_ai_obstacle *obstacles,
                                 int obstacle_count)
{
    float worst = 1.0e30f;
    int i;
    for (i = 0; i < obstacle_count; i++) {
        float radius = obstacles[i].radius > 0.0f ? obstacles[i].radius
                                                  : 0.0f;
        float effective = radius + agent_radius + clearance;
        float rel_x = position.x - obstacles[i].position.x;
        float rel_z = position.z - obstacles[i].position.z;
        float rel_vx = velocity.x - obstacles[i].velocity.x;
        float rel_vz = velocity.z - obstacles[i].velocity.z;
        float speed_sq = rel_vx * rel_vx + rel_vz * rel_vz;
        float t = 0.0f;
        float dx, dz, margin;
        if (speed_sq > 0.000001f) {
            t = -(rel_x * rel_vx + rel_z * rel_vz) / speed_sq;
            if (t < 0.0f) t = 0.0f;
            if (t > MGE_AI_STEER_HORIZON) t = MGE_AI_STEER_HORIZON;
        }
        dx = rel_x + rel_vx * t;
        dz = rel_z + rel_vz * t;
        margin = sqrtf(dx * dx + dz * dz) - effective;
        if (margin < worst) worst = margin;
    }
    return worst;
}

mge_vec3 mge_ai_steer_avoid(mge_vec3 position, mge_vec3 target,
                            float speed, float agent_radius,
                            const mge_ai_obstacle *obstacles,
                            int obstacle_count, float clearance)
{
    /* Desvios candidatos em radianos, do menor para o maior; o lado
     * positivo (direita do pedestre) vem antes do negativo em cada
     * magnitude, entao o empate de frente desvia para a direita. */
    static const float offsets[] = {
        0.0f,
        0.174533f, -0.174533f,   /* 10 graus */
        0.349066f, -0.349066f,   /* 20 graus */
        0.523599f, -0.523599f,   /* 30 graus */
        0.785398f, -0.785398f,   /* 45 graus */
        1.047198f, -1.047198f,   /* 60 graus */
        1.396263f, -1.396263f,   /* 80 graus */
        1.745329f, -1.745329f,   /* 100 graus */
        2.181662f, -2.181662f,   /* 125 graus */
        2.617994f, -2.617994f,   /* 150 graus */
        3.141593f                /* meia-volta */
    };
    static const float speed_factors[] = {1.0f, 0.5f};
    float dx, dz, distance, dir_x, dir_z, right_x, right_z;
    mge_vec3 best_safe_vel, best_any_vel;
    float best_safe_cost = 1.0e30f;
    float best_any_margin = -1.0e30f;
    float best_any_cost = 1.0e30f;
    int have_safe = 0;
    int f, o;

    if (speed <= 0.0f) return mge_vec3_make(0.0f, 0.0f, 0.0f);
    dx = target.x - position.x;
    dz = target.z - position.z;
    distance = sqrtf(dx * dx + dz * dz);
    if (distance < 0.0001f) return mge_vec3_make(0.0f, 0.0f, 0.0f);
    dir_x = dx / distance;
    dir_z = dz / distance;
    /* Direita de (x,z) vista de cima e (-z,x), como no walker. */
    right_x = -dir_z;
    right_z = dir_x;
    if (agent_radius < 0.0f) agent_radius = 0.0f;
    if (clearance < 0.0f) clearance = 0.0f;
    if (!obstacles || obstacle_count <= 0) {
        return mge_vec3_make(dir_x * speed, 0.0f, dir_z * speed);
    }

    best_safe_vel = mge_vec3_make(0.0f, 0.0f, 0.0f);
    best_any_vel = best_safe_vel;

    /* Candidatas em movimento: velocidade cheia primeiro, depois
     * meia (com penalidade de custo, para preferir desviar a
     * frear). Custo = desvio de direcao + penalidade de velocidade
     * - bonus pequeno pela folga sobrando, que evita raspar no
     * limite do raio+folga quando um desvio um pouco maior e folgado. */
    for (f = 0; f < 2; f++) {
        for (o = 0; o < (int)(sizeof(offsets) / sizeof(offsets[0])); o++) {
            float angle = offsets[o];
            float cos_a = cosf(angle);
            float sin_a = sinf(angle);
            float cand_speed = speed * speed_factors[f];
            mge_vec3 velocity = mge_vec3_make(
                (dir_x * cos_a + right_x * sin_a) * cand_speed, 0.0f,
                (dir_z * cos_a + right_z * sin_a) * cand_speed);
            float margin = steer_min_clearance(position, velocity,
                                               agent_radius, clearance,
                                               obstacles, obstacle_count);
            float capped = margin > 2.0f ? 2.0f : margin;
            float cost = (angle < 0.0f ? -angle : angle) +
                         (1.0f - speed_factors[f]) * 2.4f -
                         0.03f * capped;
            if (margin >= 0.0f && cost < best_safe_cost - 0.000001f) {
                best_safe_cost = cost;
                best_safe_vel = velocity;
                have_safe = 1;
            }
            if (margin > best_any_margin + 0.000001f ||
                (margin > best_any_margin - 0.000001f &&
                 cost < best_any_cost)) {
                best_any_margin = margin;
                best_any_cost = cost;
                best_any_vel = velocity;
            }
        }
    }

    /* Candidata parado: custo alto, so vence se nenhuma em movimento
     * for segura (ex.: veiculo cruzando bem na frente). */
    {
        mge_vec3 velocity = mge_vec3_make(0.0f, 0.0f, 0.0f);
        float margin = steer_min_clearance(position, velocity,
                                           agent_radius, clearance,
                                           obstacles, obstacle_count);
        float capped = margin > 2.0f ? 2.0f : margin;
        float cost = 3.5f - 0.03f * capped;
        if (margin >= 0.0f && cost < best_safe_cost - 0.000001f) {
            best_safe_cost = cost;
            best_safe_vel = velocity;
            have_safe = 1;
        }
        if (margin > best_any_margin + 0.000001f ||
            (margin > best_any_margin - 0.000001f &&
             cost < best_any_cost)) {
            best_any_margin = margin;
            best_any_cost = cost;
            best_any_vel = velocity;
        }
    }

    /* Sem candidata segura, devolve a que mais se afasta do perigo
     * (escape de quem ja esta dentro da folga). */
    return have_safe ? best_safe_vel : best_any_vel;
}

int mge_ai_walker_update_avoid(mge_ai_walker *walker,
                               const mge_ai_obstacle *obstacles,
                               int obstacle_count, float agent_radius,
                               float clearance, float dt)
{
    float dx, dz, distance, step;
    mge_vec3 velocity;
    if (!walker) return 1;
    if (walker->arrived) return 1;

    dx = walker->target.x - walker->position.x;
    dz = walker->target.z - walker->position.z;
    distance = sqrtf(dx * dx + dz * dz);
    step = walker->speed * (dt > 0.0f ? dt : 0.0f);
    if (distance <= step || distance < 0.0001f) {
        walker->position.x = walker->target.x;
        walker->position.z = walker->target.z;
        walker->arrived = 1;
        return 1;
    }
    if (step <= 0.0f) return 0;

    velocity = mge_ai_steer_avoid(walker->position, walker->target,
                                  walker->speed, agent_radius,
                                  obstacles, obstacle_count, clearance);
    walker->position.x += velocity.x * dt;
    walker->position.z += velocity.z * dt;
    return 0;
}
