#ifndef NRIO_NAND_PAGE_H
#define NRIO_NAND_PAGE_H

#include "../nrio.h"

/* Page operations use the selected NAND page and the FTL's shared buffers. */
enum {
    NRIO_PAGE_READ_SPARE = 1,
    NRIO_PAGE_READ_SECTOR_ECC = 2,
    NRIO_PAGE_STAGE_SECTOR = 3,
    NRIO_PAGE_PROGRAM_SPARE = 4,
    NRIO_PAGE_WRITE_SECTOR_ECC = 5,
    NRIO_PAGE_RESTORE_SECTOR = 6,
    NRIO_PAGE_ERASE_BLOCK = 7,
    NRIO_PAGE_WRITE_MARKER_PAGE = 8,
    NRIO_PAGE_PAD_SECTOR = 9,
    NRIO_PAGE_READ_PAGE_MARKER = 10,
    NRIO_PAGE_READ_RAW_SECTOR = 11,
};

void nrio_set_nand_address(u32 address);
void nrio_select_physical_page(u32 block, u32 page);
void nrio_page_operation(u32 operation);
u32 nrio_copy_nand_pages(u8 source, u8 destination, u8 first_page, u8 end_page);
unsigned nrio_decode_nand_status(void);
int nrio_correct_ecc(const u8 *expected, const u8 *actual, u8 *data);
u8 nrio_count_bits(u32 value);

#endif
