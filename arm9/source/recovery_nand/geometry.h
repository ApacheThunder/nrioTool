#pragma once
#include <stdint.h>

// The raw reader and layout checks must agree on the physical capacity.
static inline uint32_t nrio_nand_sectors(uint32_t id)
{
    uint8_t maker = id;
    if (maker != 0xec && maker != 0xad && maker != 0x2c && maker != 0x98) {
        return 0;
    }

    // The original NRIO geometry subtracts 64 blocks for the hidden region.
    // Recover the full physical capacity by using the complete block count.
    uint8_t device = id >> 8;
    uint32_t sectors_per_128_mib = 128 * 1024 * 1024 / 512u;
    if (device == 0x74 || device == 0x79 || device == 0xc1 || device == 0xf1) {
        return sectors_per_128_mib;
    } else if (device == 0x71 || device == 0xca || device == 0xda) {
        return sectors_per_128_mib * 2;
    } else if (device == 0xcc || device == 0xdc) {
        return sectors_per_128_mib * 4;
    } else if (device == 0xc3 || device == 0xd3) {
        return sectors_per_128_mib * 8;
    } else if (device == 0xc5 || device == 0xd5) {
        return sectors_per_128_mib * 16;
    }
    return 0;
}

static inline unsigned nrio_nand_pages(uint32_t id)
{
    return id & (0x20u << 24) ? 128 : 64;
}
