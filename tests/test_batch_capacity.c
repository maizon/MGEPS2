#include <assert.h>
#include <math.h>
#include "mgeps2/batch_capacity.h"

int main(void)
{
    /* Untextured: two 64-bit GS slots per vertex. */
    assert(mge_batch_capacity_fits(0, 6, 2, 3));
    assert(mge_batch_capacity_fits(2, 6, 2, 2));
    assert(!mge_batch_capacity_fits(2, 6, 2, 3));
    assert(!mge_batch_capacity_fits(7, 6, 2, 0));
    /* Textured: ST + RGBAQ + XYZ2 per vertex. */
    assert(mge_batch_capacity_fits(9, 27, 3, 6));
    assert(!mge_batch_capacity_fits(10, 27, 3, 6));
    /* Exact and one-past boundaries, zero-sized reservation. */
    assert(mge_batch_capacity_fits(24, 24, 3, 0));
    assert(mge_batch_capacity_fits(21, 24, 3, 1));
    assert(!mge_batch_capacity_fits(22, 24, 3, 1));
    /* Reject invalid values without overflowing multiplication. */
    assert(!mge_batch_capacity_fits(-1, 24, 3, 1));
    assert(!mge_batch_capacity_fits(0, -1, 3, 1));
    assert(!mge_batch_capacity_fits(0, 24, 0, 1));
    assert(!mge_batch_capacity_fits(0, 24, 3, -1));
    assert(!mge_batch_capacity_fits(0, 24, 3, 2147483647));
    assert(mge_batch_float_valid(0.0f));
    assert(mge_batch_float_valid(-1.0e20f));
    assert(!mge_batch_float_valid(NAN));
    assert(!mge_batch_float_valid(INFINITY));
    assert(!mge_batch_float_valid(-INFINITY));
    return 0;
}
