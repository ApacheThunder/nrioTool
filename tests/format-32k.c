#include "udisk/runtime.h"
#include "udisk/menu/format-check.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t prefix[UDISK_ALIGNED_32K_MAX_PREFIX_SECTORS * 512];
static uint8_t work[UDISK_FORMAT_WORKSPACE_BYTES];

static bool write_sectors(void *unused, uint32_t lba, uint32_t count, const uint8_t *data)
{
    (void)unused;
    assert(count && lba + count <= UDISK_ALIGNED_32K_MAX_PREFIX_SECTORS);
    memcpy(prefix + lba * 512, data, count * 512);
    return true;
}

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }

static void check_volume(uint32_t sectors, unsigned bits)
{
    const struct udisk_format_io io = {NULL, write_sectors};
    uint32_t start;
    memset(prefix, 0xa5, sizeof(prefix));
    assert(udisk_format_aligned_32k(&io, sectors, work, &start));
    uint8_t stock[512];
    assert(udisk_build_volume_boot_sector(sectors, stock));
    assert(nrio_cluster_kib(stock)==64 && nrio_cluster_kib(prefix)==32);
    assert(nrio_format_matches(prefix,sectors,true));
    assert(nrio_format_matches(stock,sectors,false));
    assert(!nrio_format_matches(stock,sectors,true));
    assert(!nrio_format_matches(prefix,sectors,false));
    assert(!nrio_format_matches(prefix,sectors-1,true));
    stock[13]=64;
    assert(!nrio_format_matches(stock,sectors,true));
    stock[510]=0;
    assert(!nrio_cluster_kib(stock));
    assert(prefix[13] == 64 && start % 32 == 0);
    assert(udisk_aligned_32k_fat_bits(sectors, start) == bits);
    assert(!memcmp(prefix + 54, bits == 16 ? "FAT16   " : "FAT12   ", 8));
    uint32_t reserved = le16(prefix + 14), size = le16(prefix + 22);
    assert(start == reserved + 2 * size + le16(prefix + 17) / 16);
    uint32_t entries = (sectors - start) / prefix[13] + 2;
    assert((entries * bits + 7) / 8 <= size * 512);
    const uint8_t *first = prefix + reserved * 512;
    assert(first[0] == 0xf8 && first[1] == 0xff && first[2] == 0xff);
    assert(first[3] == (bits == 16 ? 0xff : 0));
    assert(!memcmp(first, first + size * 512, size * 512));
}

int main(void)
{
    assert(udisk_aligned_32k_fat_bits(64 + 4084 * 64, 64) == 12);
    assert(udisk_aligned_32k_fat_bits(96 + 4085 * 64, 96) == 16);
    check_volume(62 * (15 * 256 - 64), 12);  /* 128 MiB NAND */
    check_volume(62 * (31 * 256 - 64), 16);  /* 256 MiB NAND */
    check_volume(62 * (127 * 512 - 128), 16); /* 2 GiB NAND */
    puts("32 KiB FAT12 and FAT16 format checks passed.");
}
