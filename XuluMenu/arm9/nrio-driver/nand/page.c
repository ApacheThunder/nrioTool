#include "../ftl/state.h"
#include "page.h"
#include "../card/bus.h"
#include "../ftl/mapping.h"

void nrio_clear_block_map(void)
{
    u32 index;
    for (index = 0; index != 62; ++index) {
        nrio_logical_block_map[index] = 0xff;
    }
}

void nrio_set_nand_address(u32 address)
{
    nrio_nand_address = address;
}

/* A zone-local slot maps to a physical erase block relative to the data base. */
void nrio_select_physical_page(u32 block, u32 page)
{
    nrio_nand_address = nrio_nand_data_base +
        ((nrio_physical_block_table[block] * nrio_pages_per_block + page) << 11);
}

u8 nrio_find_free_block(void)
{
    u8 index = nrio_zone_free_cursor[nrio_current_zone];
    do {
        if (nrio_free_block_table[index] == 0xff) {
            return index;
        }
        ++index;
        if (index >= 64) {
            index = 0;
        }
    } while (index != nrio_zone_free_cursor[nrio_current_zone]);
    return 0;
}

unsigned nrio_decode_nand_status(void)
{
    u8 status = nrio_read_status();
    if ((status & 0x40) == 0) {
        return 2;
    }
    if (status & 0x80) {
        return (status & 1) ? 2 : 0;
    }
    return 3;
}

/* Scan starting at the zone cursor, erasing a candidate before returning it.
 * Failed candidates become unavailable and 0xff means no block was obtained. */
u8 nrio_allocate_free_block(void)
{
    u8 block = nrio_zone_free_cursor[nrio_current_zone];

    do {
        if (nrio_free_block_table[block] == 0xff) {
            nrio_select_physical_page(block, 0);
            nrio_page_operation(NRIO_PAGE_ERASE_BLOCK);
            u32 status = nrio_decode_nand_status();
            if (nrio_bus_fault) return 0xff;
            if (status == 0) {
                nrio_free_block_table[block] = status;
                nrio_zone_free_cursor[nrio_current_zone] = block;
                return block;
            }
            nrio_free_block_table[block] = 0xfe;
        }
        ++block;
        if (block >= 64) {
            block = 0;
        }
    } while (nrio_zone_free_cursor[nrio_current_zone] != block);

    return 0xff;
}
