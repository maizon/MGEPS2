#ifndef MGEPS2_BATCH_CAPACITY_H
#define MGEPS2_BATCH_CAPACITY_H

/* Safe preflight and scalar validation for packed GS/VU submissions. */
static inline int mge_batch_float_valid(float value)
{
    return value == value && value <= 1.0e20f && value >= -1.0e20f;
}

/* Division avoids signed overflow in count + stride * vertices. */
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
