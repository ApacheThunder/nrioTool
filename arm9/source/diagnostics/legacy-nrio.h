#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { LEGACY_CHUNK=16384, LEGACY_LIMIT=2048, LEGACY_PAGES=4 };
extern const uint32_t legacy_offsets[LEGACY_PAGES], legacy_crc[LEGACY_PAGES];
struct legacy_entry {
    char name[128], alias[13];
    bool directory;
    uint16_t first;
    uint32_t bytes;
};
struct legacy_volume {
    bool (*raw)(uint32_t sector, uint32_t count, void *out);
    bool (*b7)(uint32_t address, uint32_t *out);
    bool snapshot, single_fat;
    unsigned map_pages;
    uint32_t capacity, sectors, block, root, root_entries, data, clusters;
    uint32_t map[LEGACY_CHUNK*LEGACY_PAGES/4], scratch[LEGACY_CHUNK/4];
    uint16_t fat[2][65536];
    uint8_t visited[8192];
};
// Positive continues or selects, zero skips a candidate, negative cancels.
typedef int (*legacy_scan_fn)(uint32_t lba, uint32_t capacity, bool found);
bool legacy_scan(struct legacy_volume *, legacy_scan_fn);
bool legacy_open(struct legacy_volume *v, bool snapshot);
int legacy_list(struct legacy_volume *v, uint16_t first, struct legacy_entry *out);

struct legacy_file {
    uint16_t *chain;
    uint32_t size, position;
};
bool legacy_file_open(struct legacy_volume *,const struct legacy_entry *,struct legacy_file *);
int legacy_file_read(struct legacy_volume *,struct legacy_file *,void *,unsigned);

bool legacy_read_sectors(struct legacy_volume *, unsigned, unsigned, void *);
