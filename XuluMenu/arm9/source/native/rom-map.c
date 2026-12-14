#include "rom-map.h"

#include <string.h>

enum { SECTORS_PER_MAP_ENTRY = NRIO_LAUNCH_CHUNK / 512 };

struct map_context {
    nrio_launch_read read;
    void *io;
    uint32_t *map, count, needed;
};

static bool read_sector(void *context, uint32_t lba, uint8_t data[512])
{
    struct map_context *m = context;
    return m->read(m->io, lba, data);
}

static bool cluster_to_map(void *context, uint32_t lba, uint32_t sectors)
{
    struct map_context *m = context;
    if (sectors % SECTORS_PER_MAP_ENTRY) return false;

    for (uint32_t at = 0; at < sectors; at += SECTORS_PER_MAP_ENTRY) {
        if (m->count == m->needed) return false;
        m->map[m->count++] = lba + at;
    }
    return true;
}

enum nrio_launch_chain_result xulu_collect_rom_lbas(nrio_launch_read read,
    void *context, uint32_t first_cluster, uint32_t bytes,
    uint32_t *map, uint32_t capacity, struct xulu_native_map *out)
{
    if (!out) return NRIO_LAUNCH_CHAIN_INVALID;
    memset(out, 0, sizeof(*out));
    if (!read || !map || !bytes) return NRIO_LAUNCH_CHAIN_INVALID;

    uint32_t needed = (bytes - 1) / NRIO_LAUNCH_CHUNK + 1;
    if (needed > XULU_MAP_MAX || needed > capacity) return NRIO_LAUNCH_CHAIN_INVALID;
    struct map_context m = {read, context, map, 0, capacity};
    enum nrio_launch_chain_result status = nrio_walk_launch_chain(
        read_sector, NULL, cluster_to_map, &m, first_cluster, bytes, &out->chain);
    if (status != NRIO_LAUNCH_CHAIN_OK) return status;
    if (m.count < needed) return NRIO_LAUNCH_CHAIN_INVALID;
    out->entries = m.count;
    return NRIO_LAUNCH_CHAIN_OK;
}

enum nrio_launch_chain_result xulu_resolve_rom_map(xulu_physical_sector physical,
    void *io, uint32_t *map, struct xulu_native_map *out)
{
    if (!physical || !map || !out || !out->entries || out->entries > XULU_MAP_MAX)
        return NRIO_LAUNCH_CHAIN_INVALID;
    const uint32_t needed = out->entries;
    out->entries = 0;
    for (uint32_t entry = 0; entry < needed; ++entry) {
        const uint32_t lba = map[entry];
        uint32_t first = 0;
        // Check each sector. Matching endpoints alone cannot certify the
        // middle of a chunk when a NAND block is being replaced.
        for (uint32_t i = 0; i < SECTORS_PER_MAP_ENTRY; ++i) {
            uint32_t address = 0;
            enum xulu_map_failure failure = XULU_MAP_NO_FAILURE;
            if (!physical(io, lba + i, &address))
                failure = XULU_MAP_UNMAPPED;
            else if (i == 0 && (address & (NRIO_LAUNCH_CHUNK - 1)))
                failure = XULU_MAP_UNALIGNED;
            else if (i && address != first + i * 512)
                failure = XULU_MAP_SPLIT;
            if (failure != XULU_MAP_NO_FAILURE) {
                out->failure = failure;
                out->failed_lba = lba + i;
                out->failed_entry = entry;
                out->failed_address = address;
                return NRIO_LAUNCH_CHAIN_INVALID;
            }
            if (i == 0) first = address;
        }
        map[entry] = first;
    }

    // Hash the actual little-endian map words, not host-endian storage.
    uint32_t hash = UINT32_C(2166136261);
    for (uint32_t i = 0; i < needed; ++i)
        for (unsigned shift = 0; shift < 32; shift += 8)
            hash = (hash ^ ((map[i] >> shift) & 0xff)) * UINT32_C(16777619);
    out->entries = needed;
    out->first_address = map[0];
    out->last_address = map[needed - 1];
    out->digest = hash;
    return NRIO_LAUNCH_CHAIN_OK;
}

enum nrio_launch_chain_result xulu_build_rom_map(nrio_launch_read read,
    xulu_physical_sector physical, void *context, uint32_t first_cluster, uint32_t bytes,
    uint32_t *map, uint32_t capacity, struct xulu_native_map *out)
{
    enum nrio_launch_chain_result status = xulu_collect_rom_lbas(
        read, context, first_cluster, bytes, map, capacity, out);
    return status == NRIO_LAUNCH_CHAIN_OK
         ? xulu_resolve_rom_map(physical, context, map, out) : status;
}
