#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { FULL_CHUNK = 128, FULL_INTERVAL = 8192, FULL_BUFFER = FULL_CHUNK*512 };

struct full_dump {
    char name[24], final[64], part[64], record[64];
    uint32_t id, sectors, fingerprint, saved, crc, tail, slot, existing;
};

struct full_io {
    bool (*read)(uint32_t sector, uint32_t count, void *data);
    bool (*progress)(bool checking, uint32_t done, uint32_t total);
};

enum full_result {
    FULL_OK, FULL_PAUSED, FULL_READ, FULL_WRITE, FULL_METADATA,
    FULL_CHANGED, FULL_CORRUPT, FULL_RENAME, FULL_NAMES
};

// Supply FULL_BUFFER bytes. Planning never creates or changes a file.
enum full_result full_plan(struct full_dump *job, const char *root, uint32_t id,
                           uint32_t sectors, bool fresh, const struct full_io *io, void *buf);
enum full_result full_run(struct full_dump *job, const struct full_io *io, void *buf);

#ifdef __cplusplus
}
#endif
