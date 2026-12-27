#ifndef NRIO_LAUNCH_CHECK_H
#define NRIO_LAUNCH_CHECK_H

#include <stdbool.h>
#include <stdint.h>

#ifdef XULU_MENU
enum { NRIO_LAUNCH_CHUNK = 0x4000, NRIO_LAUNCH_MAX = 32768 };
#else
enum { NRIO_LAUNCH_CHUNK = 0x4000, NRIO_LAUNCH_MAX = 0x10000 / 4 };
#endif
enum nrio_launch_chain_result {
    NRIO_LAUNCH_CHAIN_OK, NRIO_LAUNCH_CHAIN_IO, NRIO_LAUNCH_CHAIN_LAYOUT,
    NRIO_LAUNCH_CHAIN_INVALID, NRIO_LAUNCH_CHAIN_CANCELLED,
};
enum nrio_chain_issue {
    NRIO_CHAIN_NONE, NRIO_CHAIN_SHORT, NRIO_CHAIN_BAD_LINK, NRIO_CHAIN_LIMIT
};
struct nrio_launch_chain {
    uint32_t first_sector, last_sector, runs;
    uint32_t visited, needed, last_cluster, next_cluster, fat_sector, cluster_sectors;
    unsigned fat_bits;
    enum nrio_chain_issue issue;
};
typedef bool (*nrio_launch_read)(void *, uint32_t sector, uint8_t bytes[512]);
typedef bool (*nrio_launch_continue)(void *);
typedef bool (*nrio_launch_visit)(void *, uint32_t first_sector, uint32_t cluster_sectors);
enum nrio_launch_chain_result nrio_walk_launch_chain(nrio_launch_read, nrio_launch_continue,
    nrio_launch_visit, void *context, uint32_t first_cluster, uint32_t file_bytes,
    struct nrio_launch_chain *);
enum nrio_launch_chain_result nrio_check_launch_chain(nrio_launch_read, nrio_launch_continue,
    void *context, uint32_t first_cluster, uint32_t file_bytes, struct nrio_launch_chain *);
#endif
