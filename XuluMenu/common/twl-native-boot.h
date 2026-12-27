#ifndef XULU_TWL_NATIVE_BOOT_H
#define XULU_TWL_NATIVE_BOOT_H

#include <stdbool.h>
#include <stdint.h>
#include "retail-nand.h"

enum { XULU_NATIVE_DSI = 1, XULU_NATIVE_DS_FROM_DSI = 2 };

enum {
    XULU_TWL_STAGE_BASE = 0x02600000,
    XULU_TWL_STAGE_DATA = 0x02602000,
    XULU_TWL_STAGE_END = 0x02a00000,
    XULU_TWL_RAM_BEGIN = 0x02004000,
    XULU_TWL_RAM_END = 0x02ff4000,
    // Reserved handoff marker, outside the valid physical B7 slot range.
    XULU_DS_HOMEBREW_SLOT = 1,
    XULU_DS_HOMEBREW_MAGIC = 0x58484231,
    XULU_TWL_NATIVE_MAGIC = 0x5854574c,
};

struct xulu_twl_staging {
    uint8_t header[0x1000];
    uint8_t raw_sample[512];
    uint32_t size, sample_offset, hashes[4], magic;
};

struct xulu_twl_segment {
    uint32_t offset, entry, target, length, staging;
};

static inline uint32_t xulu_twl_word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint32_t xulu_twl_checksum(const uint8_t *bytes, uint32_t length)
{
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < length; ++i)
        hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

// Both launch paths use a staging window that cannot overlap the
// executable ranges. Plain DS ARM7 data can also live in legacy WRAM.
static inline bool xulu_layout_segments(const struct xulu_twl_staging *stage,
                                        struct xulu_twl_segment images[4], bool enhanced)
{
    static const unsigned fields[] = {0x20, 0x30, 0x1c0, 0x1d0};
    if (stage->size < 0x1000) return false;
    const unsigned count = enhanced ? 4 : 2;
    uint32_t work = XULU_TWL_STAGE_DATA;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *p = stage->header + fields[i];
        struct xulu_twl_segment image = {xulu_twl_word(p), xulu_twl_word(p + 4),
            xulu_twl_word(p + 8), xulu_twl_word(p + 12), work};
        uint32_t begin = enhanced ? XULU_TWL_RAM_BEGIN : 0x02000000;
        uint32_t limit = enhanced ? XULU_TWL_RAM_END : 0x023f4000;
        if (!enhanced && i == 1 && image.target >= 0x037f8000) {
            begin = 0x037f8000;
            limit = 0x0380ff00;
        }
        if (!image.length || image.offset < (enhanced ? 0x1000u : 0x200u) ||
            image.offset >= stage->size || image.length > stage->size - image.offset ||
            image.target & 3u || image.target < begin || image.target >= limit ||
            image.length > limit - image.target || image.length > XULU_TWL_STAGE_END - work)
            return false;
        const uint32_t end = image.target + image.length;
        if (image.target < XULU_TWL_STAGE_END && end > XULU_TWL_STAGE_BASE) return false;
        if (i < 2) {
            const uint32_t entry = image.entry & ~1u;
            if (entry < image.target || entry >= end) return false;
        }
        for (unsigned j = 0; j < i; ++j)
            if (image.target < images[j].target + images[j].length && images[j].target < end)
                return false;
        images[i] = image;
        work += (image.length + 3u) & ~3u;
    }
    return true;
}

// DSi cartridge titles use the retail title category and reversed game
// code. Do not send downloadable applications through the Slot-1 route.
static inline bool xulu_twl_only_cart(const uint8_t *h)
{
    if (h[0x12]!=3 || ((h[0x96] || h[0x97]) && !xulu_nand_id(h)) || xulu_twl_word(h+0x234)!=0x00030000) return false;
    for (unsigned i=0;i<4;i++) if (h[0x230+i]!=h[15-i]) return false;
    return true;
}

static inline bool xulu_twl_layout(const struct xulu_twl_staging *stage,
                                   struct xulu_twl_segment images[4], bool enhanced)
{
    // Enhanced retail cards also provide the legacy DS executable pair.
    // Keep the original header intact for the ARM7 readback comparison.
    const unsigned unit = stage->header[0x12];
    return (unit == 2 || (!enhanced && unit == 0) || (enhanced && xulu_twl_only_cart(stage->header))) &&
           xulu_layout_segments(stage, images, enhanced);
}

// DS compatibility path. Unit 02 includes an NTR
// pair, even when ARM9i and ARM7i are present. Both CPUs check the same
// two segments, without changing the file header or retail validation.
static inline bool xulu_ds_homebrew_layout(const struct xulu_twl_staging *s,
                                           struct xulu_twl_segment images[4])
{
    const unsigned unit=s->header[0x12];
    if ((unit!=0 && unit!=2) || !xulu_layout_segments(s,images,false)) return false;
    if ((images[0].length | images[1].length) & 3u) return false;
    if (unit==2) {
        const uint32_t header=xulu_twl_word(s->header+0x84);
        if (header<0x1000 || images[0].offset<header || images[1].offset<header)
            return false;
    }
    return true;
}

static inline bool xulu_twl_homebrew_layout(const struct xulu_twl_staging *s,
                                            struct xulu_twl_segment images[4])
{
    // Some DS-only utilities carry an enhanced header but no i executables.
    const uint32_t header = xulu_twl_word(s->header + 0x84);
    if (s->header[0x12] != 2 || header < 0x1000 ||
        !xulu_layout_segments(s, images, true)) return false;
    for (unsigned i = 0; i < 4; ++i) {
        if (images[i].offset < header || (images[i].length & 3)) return false;
        for (unsigned j = 0; j < i; ++j)
            if (images[i].offset < images[j].offset + images[j].length &&
                images[j].offset < images[i].offset + images[i].length) return false;
    }
    return true;
}

#endif
