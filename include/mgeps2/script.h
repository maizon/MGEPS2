#ifndef MGEPS2_SCRIPT_H
#define MGEPS2_SCRIPT_H

#include <stdint.h>

/* VM minima de bytecode propria para missoes: pilha de inteiros,
 * sem alocacao dinamica, com limite de passos por tick para um
 * script em loop infinito nunca travar o jogo.
 *
 * Codificacao: 1 byte de opcode; opcodes com operando levam um
 * int32 little-endian logo depois. Enderecos de salto sao offsets
 * em bytes dentro do programa.
 *
 *   PUSH n    empilha n
 *   ADD       b=pop, a=pop, empilha a+b
 *   SUB       b=pop, a=pop, empilha a-b
 *   CMP       b=pop, a=pop, empilha -1 se a<b, 0 se a==b, 1 se a>b
 *   DUP       duplica o topo da pilha
 *   DROP      descarta o topo da pilha
 *   JMP addr  salta para addr
 *   JZ addr   v=pop; se v==0 salta para addr
 *   CALL id   chama o host com o id; o host pode pop/push na pilha
 *   WAIT n    pausa o script por n ticks (n<=0 nao pausa)
 *   HALT      encerra o script
 *
 * Os ajudantes mge_script_emit_* escrevem instrucoes num buffer do
 * chamador e retornam o novo tamanho, ou -1 se nao couber. */

#define MGE_SCRIPT_STACK_MAX 64
#define MGE_SCRIPT_DEFAULT_STEP_LIMIT 1000
/* pc(4) + wait(4) + halted(1) + sp(1) + reservado(2) + pilha */
#define MGE_SCRIPT_STATE_MAX_SIZE (12 + MGE_SCRIPT_STACK_MAX * 4)

enum {
    MGE_OP_HALT = 0,
    MGE_OP_PUSH = 1,
    MGE_OP_ADD = 2,
    MGE_OP_SUB = 3,
    MGE_OP_CMP = 4,
    MGE_OP_DUP = 5,
    MGE_OP_DROP = 6,
    MGE_OP_JMP = 7,
    MGE_OP_JZ = 8,
    MGE_OP_CALL = 9,
    MGE_OP_WAIT = 10
};

enum {
    MGE_SCRIPT_RUNNING = 0,  /* gastou o limite de passos, continua depois */
    MGE_SCRIPT_WAITING = 1,  /* parado num WAIT */
    MGE_SCRIPT_HALTED = 2,   /* executou HALT (ou programa acabou) */
    MGE_SCRIPT_ERROR = 3     /* pilha, opcode ou salto invalido */
};

typedef struct mge_script_vm mge_script_vm;

/* Callback do host para MGE_OP_CALL. Retorna 1 para continuar ou 0
 * para colocar a VM em erro. Pode usar mge_script_pop/push. */
typedef int (*mge_script_host_fn)(void *user, int call_id,
                                  mge_script_vm *vm);

struct mge_script_vm {
    const uint8_t *program;  /* bytecode do chamador, nao copiado */
    int program_size;
    int pc;                  /* offset em bytes da proxima instrucao */
    int32_t stack[MGE_SCRIPT_STACK_MAX];
    int sp;                  /* numero de itens na pilha */
    int wait_ticks;          /* ticks restantes de WAIT */
    int halted;
    int error;
    int step_limit;          /* maximo de instrucoes por tick */
    mge_script_host_fn host;
    void *host_user;
};

void mge_script_init(mge_script_vm *vm, const uint8_t *program,
                     int program_size, mge_script_host_fn host,
                     void *host_user);
void mge_script_set_step_limit(mge_script_vm *vm, int step_limit);

/* Executa ate step_limit instrucoes (ou ate WAIT/HALT/erro).
 * Retorna um dos MGE_SCRIPT_*. Chamar de novo apos HALTED/ERROR
 * apenas repete o mesmo estado. */
int mge_script_tick(mge_script_vm *vm);

/* Acesso a pilha para o host e para testes. Retornam 1 em sucesso. */
int mge_script_push(mge_script_vm *vm, int32_t value);
int mge_script_pop(mge_script_vm *vm, int32_t *out_value);
int mge_script_peek(const mge_script_vm *vm, int32_t *out_value);

/* Estado serializavel simples: pc, espera, halted e a pilha.
 * serialize retorna os bytes escritos ou -1 se nao couber.
 * deserialize valida tamanho, pc e profundidade da pilha contra o
 * programa atual da VM; retorna 1 em sucesso, 0 em rejeicao
 * (sem tocar na VM). */
int mge_script_serialize_state(const mge_script_vm *vm, uint8_t *out,
                               int capacity);
int mge_script_deserialize_state(mge_script_vm *vm, const uint8_t *in,
                                 int size);

/* Montagem de bytecode: cada emit retorna o novo tamanho do programa
 * ou -1 se a instrucao nao couber no buffer. */
int mge_script_emit(uint8_t *program, int capacity, int size, int opcode);
int mge_script_emit_operand(uint8_t *program, int capacity, int size,
                            int opcode, int32_t operand);

#endif
