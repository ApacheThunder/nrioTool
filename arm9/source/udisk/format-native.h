#ifndef NRIO_UDISK_NATIVE_FORMAT_H
#define NRIO_UDISK_NATIVE_FORMAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    UDISK_NATIVE_PAGE = 2048,
    UDISK_NATIVE_SPARE = 64,
    UDISK_NATIVE_RECORD = UDISK_NATIVE_PAGE + UDISK_NATIVE_SPARE,
};

static inline uint32_t udisk_legacy_word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

// Legacy tags encode 16 KiB chunks and a physical 128-page block index.
static inline bool udisk_legacy_geometry(uint32_t sectors, uint32_t pages)
{
    return pages == 128 && sectors >= 0x40000 && sectors <= 0x400000 &&
           !(sectors & (sectors - 1));
}

// Every group of eight pages shares one virtual chunk tag. The sequence
// identifies its physical erase block relative to the 2 MiB legacy data base.
static inline bool udisk_legacy_record(const uint8_t *s, uint32_t page, uint32_t sectors, uint32_t *tag)
{
    if (!(page % 8)) *tag = udisk_legacy_word(s);
    uint32_t parity = udisk_legacy_word(s+8), copy = udisk_legacy_word(s+12);
    if (page < 8*128 || (*tag & 127) != 4 || page >= sectors / 4 || (*tag >> 7) >= sectors / 32 ||
        udisk_legacy_word(s) != *tag || udisk_legacy_word(s+4) != page/128-8 ||
        parity >= UDISK_NATIVE_PAGE || (copy != parity && copy != ~parity) ||
        udisk_legacy_word(s+16) > 255) return false;
    for (unsigned i=20; i<UDISK_NATIVE_SPARE; ++i) if (s[i]!=255) return false;
    return true;
}

enum udisk_native_format_stage {
    UDISK_FORMAT_CHECK,
    UDISK_FORMAT_BITMAP,
    UDISK_FORMAT_ERASE,
    UDISK_FORMAT_FAT,
    UDISK_FORMAT_MAP,
    UDISK_FORMAT_COMPLETE,
    UDISK_FORMAT_TEST,
    UDISK_FORMAT_SAVE_BITMAP,
};

struct udisk_native_format_io {
    void *context;
    bool (*read)(void *context, uint32_t page, uint8_t record[UDISK_NATIVE_RECORD]);
    bool (*erase)(void *context, uint32_t first_page);
    bool (*program)(void *context, uint32_t page, const uint8_t record[UDISK_NATIVE_RECORD]);
    void (*progress)(void *context, enum udisk_native_format_stage stage, uint32_t done, uint32_t total);
};

struct udisk_native_format_report {
    enum udisk_native_format_stage stage;
    uint32_t page, bad_blocks, sectors, map_address;
    uint32_t known_bad_blocks, tested_blocks, bitmap_address;
};

/* Scratch is allocated before any write. Page addresses are always physical.
   The frontend is responsible for probing cart identity and user confirmation. */
bool udisk_native_quick_format(const struct udisk_native_format_io *io, uint32_t chip_sectors,
                                uint32_t erase_pages, struct udisk_native_format_report *report);

bool udisk_native_full_format(const struct udisk_native_format_io *io, uint32_t chip_sectors,
                              uint32_t erase_pages, struct udisk_native_format_report *report);

bool udisk_native_cluster_format(const struct udisk_native_format_io *io, uint32_t sectors,
                                 uint32_t pages, struct udisk_native_format_report *r,
                                 bool full, unsigned kib, uint32_t *data_lba);
bool udisk_native_aligned_32k_format(const struct udisk_native_format_io *io,
                                    uint32_t chip_sectors, uint32_t erase_pages,
                                    struct udisk_native_format_report *report, uint32_t *data_lba);

#endif
