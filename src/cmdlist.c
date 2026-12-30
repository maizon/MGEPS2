#include "mgeps2/cmdlist.h"

#include <stdint.h>
#include <string.h>

static int usable(const mge_cmdlist *cl)
{
    return cl != NULL && cl->storage[0] != NULL && cl->storage[1] != NULL &&
           cl->capacity_bytes >= MGE_CMDLIST_QWORD_BYTES &&
           (cl->building == 0 || cl->building == 1);
}

static void clear_list(mge_cmdlist *cl, int index)
{
    cl->used_bytes[index] = 0;
    cl->command_count[index] = 0;
}

int mge_cmdlist_init(mge_cmdlist *cl, void *buffer0, void *buffer1,
                     int capacity_bytes)
{
    if (cl == NULL) {
        return 0;
    }
    memset(cl, 0, sizeof(*cl));
    cl->drawing = -1;
    if (buffer0 == NULL || buffer1 == NULL || buffer0 == buffer1 ||
        capacity_bytes < MGE_CMDLIST_QWORD_BYTES ||
        capacity_bytes % MGE_CMDLIST_QWORD_BYTES != 0 ||
        (uintptr_t)buffer0 % MGE_CMDLIST_QWORD_BYTES != 0 ||
        (uintptr_t)buffer1 % MGE_CMDLIST_QWORD_BYTES != 0) {
        return 0;
    }
    cl->storage[0] = (unsigned char *)buffer0;
    cl->storage[1] = (unsigned char *)buffer1;
    cl->capacity_bytes = capacity_bytes;
    cl->building = 0;
    clear_list(cl, 0);
    clear_list(cl, 1);
    return 1;
}

void mge_cmdlist_reset(mge_cmdlist *cl)
{
    void *b0, *b1;
    int capacity;
    if (cl == NULL) {
        return;
    }
    b0 = cl->storage[0];
    b1 = cl->storage[1];
    capacity = cl->capacity_bytes;
    if (b0 == NULL || b1 == NULL) {
        memset(cl, 0, sizeof(*cl));
        cl->drawing = -1;
        return;
    }
    (void)mge_cmdlist_init(cl, b0, b1, capacity);
}

int mge_cmdlist_command_bytes(int payload_len)
{
    int payload_qwords;
    if (payload_len < 0) {
        return -1;
    }
    payload_qwords =
        (payload_len + MGE_CMDLIST_QWORD_BYTES - 1) / MGE_CMDLIST_QWORD_BYTES;
    return MGE_CMDLIST_HEADER_BYTES + payload_qwords * MGE_CMDLIST_QWORD_BYTES;
}

static void store_u32(unsigned char *dst, unsigned int value)
{
    uint32_t v = (uint32_t)value;
    memcpy(dst, &v, sizeof(v)); /* ordem nativa: EE e host concordam */
}

static unsigned int load_u32(const unsigned char *src)
{
    uint32_t v;
    memcpy(&v, src, sizeof(v));
    return (unsigned int)v;
}

int mge_cmdlist_push(mge_cmdlist *cl, unsigned int opcode,
                     const void *payload, int payload_len)
{
    int needed;
    int offset;
    unsigned char *dst;

    if (!usable(cl) || payload_len < 0 ||
        (payload_len > 0 && payload == NULL)) {
        if (cl != NULL) {
            cl->invalid++;
        }
        return -1;
    }
    needed = mge_cmdlist_command_bytes(payload_len);
    offset = cl->used_bytes[cl->building];
    if (needed > cl->capacity_bytes - offset) {
        /* Overflow: descarta inteiro, nao escreve um byte sequer. */
        cl->dropped++;
        cl->dropped_bytes += (unsigned int)needed;
        return 0;
    }
    dst = cl->storage[cl->building] + offset;
    store_u32(dst + 0, opcode);
    store_u32(dst + 4, (unsigned int)payload_len);
    store_u32(dst + 8, cl->next_sequence);
    store_u32(dst + 12, 0u);
    if (payload_len > 0) {
        memcpy(dst + MGE_CMDLIST_HEADER_BYTES, payload, (size_t)payload_len);
    }
    if (needed > MGE_CMDLIST_HEADER_BYTES + payload_len) {
        memset(dst + MGE_CMDLIST_HEADER_BYTES + payload_len, 0,
               (size_t)(needed - MGE_CMDLIST_HEADER_BYTES - payload_len));
    }
    cl->used_bytes[cl->building] = offset + needed;
    cl->command_count[cl->building]++;
    cl->next_sequence++;
    cl->pushed++;
    if (cl->used_bytes[cl->building] > cl->peak_used_bytes) {
        cl->peak_used_bytes = cl->used_bytes[cl->building];
    }
    return 1;
}

int mge_cmdlist_vblank(mge_cmdlist *cl)
{
    int finished;
    if (!usable(cl)) {
        return -1;
    }
    finished = cl->building;
    cl->drawing = finished;
    cl->building = finished ^ 1;
    clear_list(cl, cl->building);
    cl->frames++;
    cl->last_frame_bytes = cl->used_bytes[finished];
    cl->last_frame_commands = cl->command_count[finished];
    return cl->last_frame_bytes;
}

int mge_cmdlist_drawing_count(const mge_cmdlist *cl)
{
    if (!usable(cl) || cl->drawing < 0) {
        return -1;
    }
    return cl->command_count[cl->drawing];
}

int mge_cmdlist_drawing_get(const mge_cmdlist *cl, int index,
                            unsigned int *opcode,
                            const unsigned char **payload,
                            int *payload_len)
{
    const unsigned char *base;
    int offset = 0;
    int i;
    if (!usable(cl) || cl->drawing < 0 || index < 0 ||
        index >= cl->command_count[cl->drawing]) {
        return 0;
    }
    base = cl->storage[cl->drawing];
    for (i = 0; i < index; i++) {
        int len = (int)load_u32(base + offset + 4);
        offset += mge_cmdlist_command_bytes(len);
    }
    if (opcode != NULL) {
        *opcode = load_u32(base + offset + 0);
    }
    if (payload_len != NULL) {
        *payload_len = (int)load_u32(base + offset + 4);
    }
    if (payload != NULL) {
        *payload = base + offset + MGE_CMDLIST_HEADER_BYTES;
    }
    return 1;
}

void mge_cmdlist_get_stats(const mge_cmdlist *cl, mge_cmdlist_stats *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->drawing_used_bytes = -1;
    out->drawing_commands = -1;
    if (!usable(cl)) {
        return;
    }
    out->frames = cl->frames;
    out->pushed = cl->pushed;
    out->dropped = cl->dropped;
    out->dropped_bytes = cl->dropped_bytes;
    out->invalid = cl->invalid;
    out->peak_used_bytes = cl->peak_used_bytes;
    out->peak_used_qwords = cl->peak_used_bytes / MGE_CMDLIST_QWORD_BYTES;
    out->last_frame_bytes = cl->last_frame_bytes;
    out->last_frame_qwords = cl->last_frame_bytes / MGE_CMDLIST_QWORD_BYTES;
    out->last_frame_commands = cl->last_frame_commands;
    out->building_used_bytes = cl->used_bytes[cl->building];
    out->building_used_qwords =
        out->building_used_bytes / MGE_CMDLIST_QWORD_BYTES;
    out->building_remaining_bytes =
        cl->capacity_bytes - out->building_used_bytes;
    out->building_commands = cl->command_count[cl->building];
    if (cl->drawing >= 0) {
        out->drawing_used_bytes = cl->used_bytes[cl->drawing];
        out->drawing_commands = cl->command_count[cl->drawing];
    }
}
