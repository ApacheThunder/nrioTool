#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif

struct fa_io {
    uint32_t capacity, identity;
    bool legacy;
    bool (*read)(uint32_t sector, uint8_t *out);
    bool (*write)(uint32_t sector, const uint8_t *data);
    bool (*poll)(uint32_t sector);
};

struct fa_counts {
    unsigned files, dirs, invalid, loops, shared, sizes, entries, lost, bad;
    uint32_t dirs_crc;
};
struct fa_volume {
    uint8_t boot[512], *fat[2], *mark;
    uint32_t sectors, size, start, root, root_entries, data, limit, root_cluster;
    // Read-only FAT16 reconstruction. Zero entries denote unowned clusters.
    uint16_t *proposed;
    unsigned fragments;
    unsigned bits, copies, active, spc, differ, conflict, recoverable, errors;
    bool mirrored, clipped, eligible, complete;
    struct fa_counts result;
    const char *failure;
};
enum fa_state { FA_UNRELATED, FA_ORIGINAL, FA_REPAIRED, FA_INTERRUPTED };
struct fa_plan { unsigned original, repaired; };
enum fa_state fa_inspect(const struct fa_io *,const struct fa_volume *,const char *path,
                         struct fa_plan *);
enum fa_result { FA_DONE, FA_CONFLICT, FA_REVERTED, FA_PARTIAL };
bool fa_scan(const struct fa_io *, struct fa_volume *, FILE *report, bool deep);
void fa_free(struct fa_volume *);
bool fa_recover(const struct fa_io *, struct fa_volume *, const char *folder, unsigned *files);
bool fa_backup(const struct fa_io *, const struct fa_volume *, const char *path);
bool fa_compare(const struct fa_volume *, const struct fa_volume *);
enum fa_result fa_apply(const struct fa_io *, const struct fa_volume *, const char *path, bool undo, bool preview);
#ifdef __cplusplus
}
#endif
