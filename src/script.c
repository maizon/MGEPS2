#include "mgeps2/script.h"

static void put_i32(uint8_t *out, int32_t value)
{
    uint32_t bits = (uint32_t)value;
    out[0] = (uint8_t)(bits & 0xffu);
    out[1] = (uint8_t)((bits >> 8) & 0xffu);
    out[2] = (uint8_t)((bits >> 16) & 0xffu);
    out[3] = (uint8_t)((bits >> 24) & 0xffu);
}

static int32_t get_i32(const uint8_t *in)
{
    uint32_t bits = (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
                    ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
    return (int32_t)bits;
}

void mge_script_init(mge_script_vm *vm, const uint8_t *program,
                     int program_size, mge_script_host_fn host,
                     void *host_user)
{
    int i;
    if (!vm) return;
    vm->program = program;
    vm->program_size = (program && program_size > 0) ? program_size : 0;
    vm->pc = 0;
    for (i = 0; i < MGE_SCRIPT_STACK_MAX; i++) vm->stack[i] = 0;
    vm->sp = 0;
    vm->wait_ticks = 0;
    vm->halted = vm->program_size == 0;
    vm->error = 0;
    vm->step_limit = MGE_SCRIPT_DEFAULT_STEP_LIMIT;
    vm->host = host;
    vm->host_user = host_user;
}

void mge_script_set_step_limit(mge_script_vm *vm, int step_limit)
{
    if (vm && step_limit > 0) vm->step_limit = step_limit;
}

int mge_script_push(mge_script_vm *vm, int32_t value)
{
    if (!vm || vm->sp >= MGE_SCRIPT_STACK_MAX) return 0;
    vm->stack[vm->sp++] = value;
    return 1;
}

int mge_script_pop(mge_script_vm *vm, int32_t *out_value)
{
    if (!vm || vm->sp <= 0) return 0;
    vm->sp--;
    if (out_value) *out_value = vm->stack[vm->sp];
    return 1;
}

int mge_script_peek(const mge_script_vm *vm, int32_t *out_value)
{
    if (!vm || vm->sp <= 0 || !out_value) return 0;
    *out_value = vm->stack[vm->sp - 1];
    return 1;
}

static int vm_fail(mge_script_vm *vm)
{
    vm->error = 1;
    return MGE_SCRIPT_ERROR;
}

int mge_script_tick(mge_script_vm *vm)
{
    int steps;
    if (!vm) return MGE_SCRIPT_ERROR;
    if (vm->error) return MGE_SCRIPT_ERROR;
    if (vm->halted) return MGE_SCRIPT_HALTED;
    if (vm->wait_ticks > 0) {
        vm->wait_ticks--;
        if (vm->wait_ticks > 0) return MGE_SCRIPT_WAITING;
        /* Espera zerou: retoma a execucao neste mesmo tick. */
    }

    for (steps = 0; steps < vm->step_limit; steps++) {
        int opcode, has_operand;
        int32_t operand = 0, a, b;
        if (vm->pc < 0 || vm->pc >= vm->program_size) {
            /* Cair fora do fim equivale a HALT; pc negativo e erro. */
            if (vm->pc == vm->program_size) {
                vm->halted = 1;
                return MGE_SCRIPT_HALTED;
            }
            return vm_fail(vm);
        }
        opcode = vm->program[vm->pc];
        has_operand = opcode == MGE_OP_PUSH || opcode == MGE_OP_JMP ||
                      opcode == MGE_OP_JZ || opcode == MGE_OP_CALL ||
                      opcode == MGE_OP_WAIT;
        if (has_operand) {
            if (vm->pc + 5 > vm->program_size) return vm_fail(vm);
            operand = get_i32(vm->program + vm->pc + 1);
        }
        vm->pc += has_operand ? 5 : 1;

        switch (opcode) {
        case MGE_OP_HALT:
            vm->halted = 1;
            return MGE_SCRIPT_HALTED;
        case MGE_OP_PUSH:
            if (!mge_script_push(vm, operand)) return vm_fail(vm);
            break;
        case MGE_OP_ADD:
        case MGE_OP_SUB:
        case MGE_OP_CMP:
            if (!mge_script_pop(vm, &b) || !mge_script_pop(vm, &a))
                return vm_fail(vm);
            if (opcode == MGE_OP_ADD)
                mge_script_push(vm, a + b);
            else if (opcode == MGE_OP_SUB)
                mge_script_push(vm, a - b);
            else
                mge_script_push(vm, a < b ? -1 : (a > b ? 1 : 0));
            break;
        case MGE_OP_DUP:
            if (!mge_script_peek(vm, &a) || !mge_script_push(vm, a))
                return vm_fail(vm);
            break;
        case MGE_OP_DROP:
            if (!mge_script_pop(vm, 0)) return vm_fail(vm);
            break;
        case MGE_OP_JMP:
            if (operand < 0 || operand > vm->program_size)
                return vm_fail(vm);
            vm->pc = operand;
            break;
        case MGE_OP_JZ:
            if (!mge_script_pop(vm, &a)) return vm_fail(vm);
            if (a == 0) {
                if (operand < 0 || operand > vm->program_size)
                    return vm_fail(vm);
                vm->pc = operand;
            }
            break;
        case MGE_OP_CALL:
            if (!vm->host || !vm->host(vm->host_user, (int)operand, vm))
                return vm_fail(vm);
            break;
        case MGE_OP_WAIT:
            if (operand > 0) {
                vm->wait_ticks = (int)operand;
                return MGE_SCRIPT_WAITING;
            }
            break;
        default:
            return vm_fail(vm);
        }
    }
    return MGE_SCRIPT_RUNNING; /* limite de passos: continua no proximo tick */
}

int mge_script_serialize_state(const mge_script_vm *vm, uint8_t *out,
                               int capacity)
{
    int needed, i;
    if (!vm || !out) return -1;
    needed = 12 + vm->sp * 4;
    if (capacity < needed) return -1;
    put_i32(out, vm->pc);
    put_i32(out + 4, vm->wait_ticks);
    out[8] = vm->halted ? 1 : 0;
    out[9] = (uint8_t)vm->sp;
    out[10] = 0;
    out[11] = 0;
    for (i = 0; i < vm->sp; i++) put_i32(out + 12 + i * 4, vm->stack[i]);
    return needed;
}

int mge_script_deserialize_state(mge_script_vm *vm, const uint8_t *in,
                                 int size)
{
    int pc, wait_ticks, sp, i;
    if (!vm || !in || size < 12) return 0;
    pc = (int)get_i32(in);
    wait_ticks = (int)get_i32(in + 4);
    sp = in[9];
    if (pc < 0 || pc > vm->program_size) return 0;
    if (wait_ticks < 0) return 0;
    if (sp > MGE_SCRIPT_STACK_MAX) return 0;
    if (size < 12 + sp * 4) return 0;
    vm->pc = pc;
    vm->wait_ticks = wait_ticks;
    vm->halted = in[8] ? 1 : 0;
    vm->error = 0;
    vm->sp = sp;
    for (i = 0; i < sp; i++) vm->stack[i] = get_i32(in + 12 + i * 4);
    return 1;
}

int mge_script_emit(uint8_t *program, int capacity, int size, int opcode)
{
    if (!program || size < 0 || size + 1 > capacity) return -1;
    program[size] = (uint8_t)opcode;
    return size + 1;
}

int mge_script_emit_operand(uint8_t *program, int capacity, int size,
                            int opcode, int32_t operand)
{
    if (!program || size < 0 || size + 5 > capacity) return -1;
    program[size] = (uint8_t)opcode;
    put_i32(program + size + 1, operand);
    return size + 5;
}
