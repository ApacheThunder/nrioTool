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

static inline bool nrio_format_matches(const uint8_t boot[512], uint32_t sectors, bool aligned32)
{
    uint8_t expected[512];
    uint32_t first;
    return nrio_cluster_kib(boot) == (aligned32 ? 32u : 64u) &&
           (aligned32 ? udisk_build_aligned_32k_boot_sector(sectors, expected, &first)
                      : udisk_build_volume_boot_sector(sectors, expected)) &&
           !memcmp(boot, expected, sizeof expected);
}
