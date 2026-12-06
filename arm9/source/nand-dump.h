#ifndef NRIO_NAND_DUMP_H
#define NRIO_NAND_DUMP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NRIO_TEST_DUMP_SECTORS = 3300, NRIO_DUMP_SECTOR_BYTES = 512 };
enum nrio_dump_result { NRIO_DUMP_OK, NRIO_DUMP_CANCELLED, NRIO_DUMP_READ_FAILED, NRIO_DUMP_SAVE_FAILED };

struct nrio_dump_ops {
    bool (*keep_going)(uint32_t done, void *context);
    bool (*read)(uint32_t lba, uint32_t count, void *buffer, void *context);
    bool (*save)(const void *buffer, uint32_t count, void *context);
    void *context;
};

/* The caller provides enough space for chunk_sectors sectors. */
enum nrio_dump_result nrio_stream_nand_dump(uint32_t first_sector, uint32_t sectors, uint32_t chunk_sectors,
    void *buffer, const struct nrio_dump_ops *ops, uint32_t *done);

#ifdef __cplusplus
}
#endif
#endif
