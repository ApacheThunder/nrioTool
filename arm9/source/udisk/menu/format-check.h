#pragma once
#include "udisk/runtime.h"
#include <string.h>

// Read the cluster size from the logical FAT volume, independently of the
// formatter's physical page verification. Zero indicates an invalid BPB.
static inline unsigned nrio_cluster_kib(const uint8_t boot[512])
{
    unsigned n = boot[13];
    if (boot[510] != 0x55 || boot[511] != 0xaa ||
        boot[11] || boot[12] != 2 || n < 2 || n > 128 || (n & (n - 1)))
        return 0;
    return n / 2;
}

static inline bool nrio_format_matches_kib(const uint8_t boot[512], uint32_t sectors, unsigned kib)
{
    uint8_t expected[512];
    uint32_t first;
    return nrio_cluster_kib(boot) == kib &&
           (kib != 64 ? udisk_build_aligned_boot_sector(kib * 2, sectors, expected, &first)
                      : udisk_build_volume_boot_sector(sectors, expected)) &&
           !memcmp(boot, expected, sizeof expected);
}

static inline bool nrio_format_matches(const uint8_t boot[512], uint32_t sectors, bool aligned32)
{
    return nrio_format_matches_kib(boot, sectors, aligned32 ? 32 : 64);
}
