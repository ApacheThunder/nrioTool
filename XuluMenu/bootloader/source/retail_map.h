#pragma once
#include <stdint.h>

// On-cart entries are 32-bit byte addresses aligned to 16 KiB. Retain
// all 18 significant bits in VRAM, using only halfword and word stores.
enum { MAP_CHUNK = 0x4000, RETAIL_MAP_BYTES = 0x10000, RETAIL_ENTRIES = RETAIL_MAP_BYTES / 4 };

struct retail_map {
    uint16_t low[RETAIL_ENTRIES];
    uint32_t high[RETAIL_ENTRIES / 16];
};

static inline void retail_map_sector(struct retail_map *map, unsigned first,
                                     const uint32_t data[128])
{
    // Each 512-byte sector starts on a group boundary. Replace every
    // high word, since the NOLOAD scratch area is not zero-initialized.
    for (unsigned group = 0; group < 128; group += 16) {
        uint32_t high = 0;
        for (unsigned j = 0; j < 16; ++j) {
            uint32_t address = data[group + j];
            // Never round a malformed entry down to a usable address.
            if (address & (MAP_CHUNK - 1)) address = 0;
            map->low[first + group + j] = (uint16_t)(address >> 14);
            high |= (address >> 30) << (2 * j);
        }
        map->high[(first + group) / 16] = high;
    }
}

static inline uint32_t retail_map_address(const struct retail_map *map, unsigned index)
{
    if (index >= RETAIL_ENTRIES) return 0;
    uint32_t high = map->high[index / 16] >> (2 * (index % 16));
    return (high << 30) | ((uint32_t)map->low[index] << 14);
}
