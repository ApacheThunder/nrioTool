#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

enum { B7_MAGIC = 0x34433742, B7_CHUNK_BYTES = 0x4000,
       B7_MAX_BYTES = 0x20000000, B7_MAX_TAGS = B7_MAX_BYTES / B7_CHUNK_BYTES };
struct b7_key {
    uint32_t magic, header, bytes, cluster, modified, chunks, rom_map;
    uint32_t fix_count, fix_map, fix_modified, overlay;
};
// One fingerprint per original source chunk. Bit zero marks a previously
// repaired chunk. No cached value is ever installed in the hardware map.
struct b7_cache {
    struct b7_key key;
    uint32_t checksum;
    uint32_t tag[];
};

static inline uint32_t b7_hash(const void *data, size_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t hash = 2166136261u;
    while (n--) hash = (hash ^ *p++) * 16777619u;
    return hash;
}

static inline uint32_t b7_tag(uint32_t address)
{
    // B7 addresses are 16 KiB aligned. Odd multiplication preserves
    // uniqueness and leaves the low bit available for the repair flag.
    return address * 2654435761u;
}

static inline uint32_t b7_checksum(const struct b7_cache *cache, unsigned chunks)
{
    return b7_hash(&cache->key, sizeof(cache->key)) ^
           b7_hash(cache->tag, chunks * sizeof(uint32_t));
}

// A temporary in-memory record may cross a .FIX write. Only the pool
// fields may change. Map addresses are still resolved from scratch.
static inline bool b7_same_source(const struct b7_key *a, const struct b7_key *b)
{
    return a->magic == b->magic && a->header == b->header &&
        a->bytes == b->bytes && a->cluster == b->cluster &&
        a->modified == b->modified && a->chunks == b->chunks &&
        a->rom_map == b->rom_map;
}

static inline const char *b7_miss(const struct b7_cache *cache, const struct b7_key *key)
{
    const struct b7_key *old = &cache->key;
    if (old->magic != B7_MAGIC || cache->checksum != b7_checksum(cache,key->chunks))
        return "cache checksum";
    if (old->header != key->header || old->bytes != key->bytes ||
        old->cluster != key->cluster || old->chunks != key->chunks ||
        old->modified != key->modified) return "ROM metadata";
    if (old->rom_map != key->rom_map) return "ROM FAT chain";
    if (old->fix_map != key->fix_map || old->fix_count != key->fix_count ||
        old->fix_modified != key->fix_modified) return "FIX changed";
    if (old->overlay != key->overlay) return "overlay changed";
    return NULL;
}
