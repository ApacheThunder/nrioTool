#include "nand-dump.h"

enum nrio_dump_result nrio_stream_nand_dump(uint32_t first_sector, uint32_t sectors, uint32_t chunk_sectors,
    void *buffer, const struct nrio_dump_ops *ops, uint32_t *done)
{
    *done = 0;
    if (!chunk_sectors || (sectors && sectors - 1 > UINT32_MAX - first_sector)) return NRIO_DUMP_READ_FAILED;
    while (*done < sectors) {
        const uint32_t remaining = sectors - *done;
        const uint32_t count = remaining < chunk_sectors ? remaining : chunk_sectors;
        if (!ops->keep_going(*done, ops->context)) return NRIO_DUMP_CANCELLED;
        if (!ops->read(first_sector + *done, count, buffer, ops->context)) return NRIO_DUMP_READ_FAILED;
        if (!ops->save(buffer, count, ops->context)) return NRIO_DUMP_SAVE_FAILED;
        *done += count;
    }
    return NRIO_DUMP_OK;
}
