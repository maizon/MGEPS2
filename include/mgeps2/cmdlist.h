#ifndef MGEPS2_CMDLIST_H
#define MGEPS2_CMDLIST_H

/* Command lists duplas (modelo testavel do padrao EE/GS):
 *
 *   - Duas listas de bytes de mesmo tamanho, fornecidas pelo
 *     chamador (no alvo: buffers alinhados p/ DMA; aqui: qualquer
 *     memoria alinhada a 16 bytes).
 *   - A EE so escreve na lista "building"; a lista "drawing" e a que
 *     o GS estaria lendo e nunca e tocada por push.
 *   - A troca de papeis so acontece em mge_cmdlist_vblank(): a
 *     building vira drawing, a antiga drawing vira building e e
 *     limpa para o proximo frame. Nao existe API de troca fora do
 *     vblank -- por construcao.
 *   - Orcamento em bytes e qwords (1 qword = 16 bytes, a unidade
 *     dos pacotes GIF/DMA): cada comando ocupa 1 qword de cabecalho
 *     + payload arredondado para qwords.
 *   - Overflow nunca corrompe: comando que nao cabe inteiro e
 *     descartado inteiro, com contador; a lista fica intacta e
 *     comandos menores seguintes ainda podem entrar.
 *
 * Formato do registro (interno, mas estavel p/ depuracao):
 *   cabecalho 16 bytes: u32 opcode, u32 payload_len,
 *                       u32 sequence (global, monotonica), u32 0
 *   payload payload_len bytes + padding zero ate multiplo de 16.
 * Sem alocacao dinamica; nenhuma lista e copiada na troca. */

#define MGE_CMDLIST_QWORD_BYTES 16
#define MGE_CMDLIST_HEADER_BYTES 16

typedef struct {
    unsigned char *storage[2];
    int capacity_bytes;   /* por lista, multiplo de 16 */
    int used_bytes[2];
    int command_count[2];
    int building;         /* 0 ou 1: lista que recebe push */
    int drawing;          /* 0 ou 1, ou -1 antes do 1o vblank */
    unsigned int next_sequence;
    /* Estatisticas acumuladas (desde init/reset): */
    unsigned int frames;          /* vblanks com troca */
    unsigned int pushed;          /* comandos aceitos */
    unsigned int dropped;         /* comandos descartados (overflow) */
    unsigned int dropped_bytes;   /* bytes que os descartes pediriam */
    unsigned int invalid;         /* push rejeitado por argumento */
    int peak_used_bytes;          /* maior ocupacao de uma lista */
    int last_frame_bytes;         /* ocupacao da lista que virou drawing */
    int last_frame_commands;
} mge_cmdlist;

typedef struct {
    unsigned int frames;
    unsigned int pushed;
    unsigned int dropped;
    unsigned int dropped_bytes;
    unsigned int invalid;
    int peak_used_bytes;
    int peak_used_qwords;
    int last_frame_bytes;
    int last_frame_qwords;
    int last_frame_commands;
    int building_used_bytes;
    int building_used_qwords;
    int building_remaining_bytes;
    int building_commands;
    int drawing_used_bytes;   /* -1 se ainda nao houve vblank */
    int drawing_commands;     /* -1 se ainda nao houve vblank */
} mge_cmdlist_stats;

/* Liga as duas listas aos buffers do chamador. capacity_bytes vale
 * para cada uma e deve ser multiplo de 16 e >= 16; os buffers devem
 * ser distintos, nao NULL e alinhados a 16 bytes. Retorna 1 se ok,
 * 0 se invalido (nesse caso `cl` fica zerado e inutilizavel ate um
 * init valido). Estado inicial: building = lista 0, drawing = -1. */
int mge_cmdlist_init(mge_cmdlist *cl, void *buffer0, void *buffer1,
                     int capacity_bytes);

/* Zera listas e estatisticas mantendo buffers/capacidade (building
 * volta a lista 0, drawing a -1). NULL nao faz nada. */
void mge_cmdlist_reset(mge_cmdlist *cl);

/* Acrescenta um comando a lista building, na ordem FIFO.
 * Retorna 1 se entrou; 0 se descartado por overflow (nao cabe
 * inteiro: nada e escrito, dropped/dropped_bytes sobem); -1 se
 * argumento invalido (cl nao inicializado, payload NULL com
 * payload_len > 0, payload_len < 0). payload_len pode ser 0 com
 * payload NULL (comando so de opcode). */
int mge_cmdlist_push(mge_cmdlist *cl, unsigned int opcode,
                     const void *payload, int payload_len);

/* Bytes que um comando ocuparia (cabecalho + payload em qwords),
 * ou -1 se payload_len < 0. Para o emissor orcar antes de montar. */
int mge_cmdlist_command_bytes(int payload_len);

/* A troca, e so aqui: building vira drawing (intacta p/ leitura),
 * a outra lista vira building limpa. Retorna os bytes da lista que
 * passou a desenhar, ou -1 se cl invalido. Vblank repetido sem push
 * desenha lista vazia (frame em branco), como no hardware. */
int mge_cmdlist_vblank(mge_cmdlist *cl);

/* Leitura da lista drawing (a que o GS leria), em ordem FIFO.
 * mge_cmdlist_drawing_count: comandos, ou -1 antes do 1o vblank.
 * mge_cmdlist_drawing_get: preenche opcode/payload/len do comando
 * `index` (payload aponta para dentro do buffer, valido ate o
 * proximo vblank/reset); qualquer saida pode ser NULL.
 * Retorna 1 se ok, 0 se index fora da faixa/sem drawing. */
int mge_cmdlist_drawing_count(const mge_cmdlist *cl);
int mge_cmdlist_drawing_get(const mge_cmdlist *cl, int index,
                            unsigned int *opcode,
                            const unsigned char **payload,
                            int *payload_len);

void mge_cmdlist_get_stats(const mge_cmdlist *cl, mge_cmdlist_stats *out);

#endif
