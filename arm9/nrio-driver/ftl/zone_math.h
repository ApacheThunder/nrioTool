#ifndef NRIO_ZONE_MATH_H
#define NRIO_ZONE_MATH_H

#include <stdint.h>

enum { NRIO_BLOCKS_PER_ZONE = 62 };

/* Logical indices fit in 16 bits even on the largest supported NAND
 * (2 GiB / 128 KiB = 16384 blocks). This reciprocal is exact across
 * the entire uint16_t range. 62 * 33825 = 2^21 - 2. Adding one to the
 * index offsets the underestimate when the index is a multiple of 62.
 * It cannot advance the quotient at remainder 61 because the
 * reciprocal underestimates, and the product fits in uint32_t.
 */
static inline uint32_t nrio_zone_for_block(uint16_t block)
{
    return (((uint32_t)block + 1u) * 33825u) >> 21;
}

static inline uint32_t nrio_block_in_zone(uint32_t block, uint32_t zone)
{
    return block - zone * NRIO_BLOCKS_PER_ZONE;
}

/* The caller gets the index from a zone split, so it is in 0..61. */
static inline uint8_t nrio_next_block_in_zone(uint8_t index)
{
    return index == NRIO_BLOCKS_PER_ZONE - 1 ? 0 : index + 1;
}

#endif
