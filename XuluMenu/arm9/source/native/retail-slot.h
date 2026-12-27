#ifndef XULU_RETAIL_SLOT_H
#define XULU_RETAIL_SLOT_H

#include <stdbool.h>
#include <stdint.h>

enum { XULU_MAP_PAGE_BYTES = 2048, XULU_MAP_PAGE_SPARE = 64 };
struct xulu_slot_io {
    void *context;
    bool (*read)(void *, uint32_t, uint32_t *, uint32_t *);
    bool (*program)(void *, uint32_t, const uint32_t *);
    bool (*erase)(void *, uint32_t);
};

enum xulu_slot_result {
    XULU_SLOT_OK, XULU_SLOT_BAD_BLOCK, XULU_SLOT_INVALID,
    XULU_SLOT_SCAN_READ, XULU_SLOT_UNKNOWN_CONTENT, XULU_SLOT_ERASE_COMMAND, XULU_SLOT_ERASE_READ,
    XULU_SLOT_ERASE_NOT_BLANK, XULU_SLOT_PROGRAM, XULU_SLOT_VERIFY_READ,
    XULU_SLOT_VERIFY_MISMATCH
};
/* Read-only lookup. Returns an exact match or a fully erased block.
 * A zero preference leaves the original publishing order in effect. */
enum xulu_slot_result xulu_find_stock_slot(const struct xulu_slot_io *,
    uint32_t erase_bytes, uint32_t data_base, uint64_t nand_end,
    const uint32_t *map, uint32_t count, uint32_t *preferred, bool *matched);

/* Compare the NAND-page-rounded map, rewrite on mismatch, then verify. */
enum xulu_slot_result xulu_publish_stock_slot(const struct xulu_slot_io *,
    uint32_t slot, uint32_t erase_bytes, uint32_t data_base, uint64_t nand_end,
    const uint32_t *map, uint32_t count);

enum xulu_slot_result xulu_publish_pair(const struct xulu_slot_io *, uint32_t, uint32_t, uint64_t, const uint32_t *, uint32_t [2]);
#endif
