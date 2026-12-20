#ifndef XULU_NATIVE_ROM_MAP_H
#define XULU_NATIVE_ROM_MAP_H

#include "launch-check.h"

enum {
    XULU_MAP_MAX = NRIO_LAUNCH_MAX,
    XULU_ROM_MAX_BYTES = XULU_MAP_MAX * NRIO_LAUNCH_CHUNK
};
#define XULU_MAP_SIZE_ERROR "ROM exceeds 256 MiB map limit."

typedef bool (*xulu_physical_sector)(void *context, uint32_t lba, uint32_t *address);

// Compare physical NAND ranges without changing the filesystem mapping.
typedef bool (*xulu_equal_range)(void *context, uint32_t a, uint32_t b, uint32_t bytes);

// Optional fallback for a single page-aligned split. Require a complete
// verified copy of the logical chunk before replacing its address.
typedef bool (*xulu_split_copy)(void *, uint32_t lba, uint32_t *address);
enum xulu_map_failure {
    XULU_MAP_NO_FAILURE,
    XULU_MAP_UNMAPPED,
    XULU_MAP_UNALIGNED,
    XULU_MAP_SPLIT
};

struct xulu_native_map {
    uint32_t entries, first_address, last_address, digest;
    enum xulu_map_failure failure;
    uint32_t failed_entry, failed_lba, failed_address, expected_address;
    struct nrio_launch_chain chain;
};

/* Keep FAT reads on the browser's driver and translate on the linked
 * driver in a separate pass. The same array holds LBAs, then addresses. */
enum nrio_launch_chain_result xulu_collect_rom_lbas(nrio_launch_read, void *,
    uint32_t first_cluster, uint32_t bytes, uint32_t *map, uint32_t capacity,
    struct xulu_native_map *);
enum nrio_launch_chain_result xulu_resolve_rom_map(xulu_physical_sector, xulu_equal_range, void *,
    uint32_t *map, struct xulu_native_map *);
enum nrio_launch_chain_result xulu_resolve_with_copies(xulu_physical_sector, xulu_equal_range,
    xulu_split_copy, void *, uint32_t *map, struct xulu_native_map *);
enum nrio_launch_chain_result xulu_build_rom_map(nrio_launch_read read,
    xulu_physical_sector physical, void *context, uint32_t first_cluster, uint32_t bytes,
    uint32_t *map, uint32_t capacity, struct xulu_native_map *out);

#endif
