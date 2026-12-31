#ifndef MGEPS2_BATCH_CAPACITY_H
#define MGEPS2_BATCH_CAPACITY_H

/* Safe preflight for packed GS slots and VU vertex collectors.
 * Division avoids signed overflow in count + stride * vertices. */
static inline int mge_batch_capacity_fits(int count, int capacity,
                                          int slots_per_vertex,
                                          int vertices)
{
    if (count < 0 || capacity < 0 || slots_per_vertex <= 0 ||
        vertices < 0 || count > capacity)
        return 0;
    return vertices <= (capacity - count) / slots_per_vertex;
}

#endif
