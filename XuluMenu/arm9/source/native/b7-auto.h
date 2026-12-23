#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifdef ARM9
#include <stdio.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "rom-map.h"
#include "launch-status.h"

enum { MAX_REPAIRS = 64 };
struct b7_plan {
    const uint32_t *logical;
    uint8_t *data;
    unsigned count;
};

// An unresolved chunk is a sentinel during discovery only. The launch
// path must replace every sentinel before publishing the map.
static inline enum nrio_launch_chain_result b7_discover(uint32_t *map,
    struct xulu_native_map *out, uint32_t bytes, xulu_physical_sector physical, xulu_equal_range equal)
{
    for (unsigned i=0; i<out->entries; ++i) {
#ifdef ARM9
        if (!(i%512)) { XULU_COUNT("Mapping %u/%lu\n",i,(unsigned long)out->entries); fflush(stdout); }
#endif
        struct xulu_native_map part = {.entries=1};
        enum nrio_launch_chain_result status =
            xulu_resolve_rom_map(physical, equal, NULL, map+i, &part);
        if (status == NRIO_LAUNCH_CHAIN_OK) continue;
        // A trimmed file can end before the last programmed NAND page
        // of its FAT allocation. Never accept a missing in-file sector.
        uint32_t offset = i * NRIO_LAUNCH_CHUNK;
        if (offset >= bytes && (part.failure == XULU_MAP_UNMAPPED || part.failure == XULU_MAP_SPLIT)) {
            out->entries = i;
            break;
        }
        bool padding = part.failure == XULU_MAP_UNMAPPED &&
            part.failed_lba - map[i] >= (bytes - offset + 511) / 512;
        if (part.failure == XULU_MAP_SPLIT || padding) {
            map[i] = UINT32_MAX;
            continue;
        }
        *out = part;
        out->failed_entry = i;
        return status;
    }
    return NRIO_LAUNCH_CHAIN_OK;
}

// Require two matching reads through the checked driver. If an ECC
// correction triggered this repair, compare with that corrected raw read.
static inline bool b7_append(struct b7_plan *plan, unsigned i, uint32_t *buf,
                             unsigned remaining, bool (*read_chunk)(uint32_t, void *, unsigned))
{
    if (!plan || plan->count >= MAX_REPAIRS) return false;
    size_t bytes = NRIO_LAUNCH_CHUNK;
    if (!(plan->count % 4)) {
        void *p = realloc(plan->data, (plan->count+4)*bytes);
        if (!p) return false;
        plan->data = p;
    }
    uint8_t *dst = plan->data + plan->count*bytes;
    uint32_t lba = plan->logical[i];
    if (!read_chunk(lba,dst,remaining) || memcmp(buf,dst,bytes) ||
        !read_chunk(lba,buf,remaining) || memcmp(buf,dst,bytes)) return false;
    ++plan->count;
    return true;
}

// Round up to a full 64 KiB FAT cluster. Repeat genuine chunks to give
// the matcher alternate locations if a page in the pool is itself weak.
static inline unsigned b7_pad(struct b7_plan *plan)
{
    unsigned padded = (plan->count + 3u) & ~3u;
    for (unsigned i=plan->count; i<padded; ++i)
        memcpy(plan->data+i*NRIO_LAUNCH_CHUNK,plan->data+(i%plan->count)*NRIO_LAUNCH_CHUNK,
               NRIO_LAUNCH_CHUNK);
    return padded;
}
