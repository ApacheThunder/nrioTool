#include "state.h"
#include "mapping.h"
#include "../nand/page.h"
/* The FTL map starts at a marked page in the reserved NAND window. */
u32 nrio_find_block_table(void)
{
    u32 address = nrio_block_table_address;

    goto check_address;

read_spare:
    nrio_set_nand_address(address);
    nrio_page_operation(NRIO_PAGE_READ_PAGE_MARKER);
    if (nrio_bus_fault) return false;
    if (nrio_check_spare_markers() != 0 || nrio_spare[11] != 0xab) {
        goto next_block;
    }
    goto found;

check_address:
    if (address != nrio_nand_data_base) {
        goto read_spare;
    }
    return false;

next_block:
    address += (u32)nrio_pages_per_block << 11;
    goto check_address;

found:
    nrio_block_table_address = address;
    return true;
}

/* Check distinctness globally in 4096-block windows using the sector
 * scratch buffer. Map reads use nrio_page_buffer instead, so the bitmap
 * survives each pass. All passes must see the same map. */
static bool validate_block_table(u32 count, u32 blocks)
{
    enum { WINDOW_BLOCKS = 4096 };
    u32 *seen = nrio_scratch;
    if (count < 64 || count > blocks) return false;

    for (u32 first = 0; first < blocks; first += WINDOW_BLOCKS) {
        for (unsigned i = 0; i < WINDOW_BLOCKS / 32; ++i) seen[i] = 0;
        for (u16 zone = 0; zone < (count >> 6); ++zone) {
            nrio_current_zone = zone;
            for (unsigned i = 0; i < 64; ++i) nrio_physical_block_table[i] = ~0u;
            nrio_load_physical_block_table();
            if (nrio_bus_fault) return false;
            for (unsigned i = 0; i < 64; ++i) {
                u32 block = nrio_physical_block_table[i];
                if (block >= blocks) return false;
                u32 index = block - first;
                if (index >= WINDOW_BLOCKS) continue;
                u32 bit = 1u << (index & 31);
                if (seen[index >> 5] & bit) return false;
                seen[index >> 5] |= bit;
            }
            u32 hash = nrio_map_fingerprint(nrio_physical_block_table);
            if (!first) nrio_zone_map_fingerprints[zone] = hash;
            else if (nrio_zone_map_fingerprints[zone] != hash) return false;
        }
    }
    return true;
}

int nrio_init_nand_geometry(u32 block_size, u16 blocks, u32 data_base, u32 mode)
{
    (void)mode;

    u8 pages_per_block = block_size >> 11;
    u8 pages_per_block_shift = (pages_per_block >> 6) + 5;
    nrio_sector_base = 62 << pages_per_block_shift;
    nrio_pages_per_block = pages_per_block;
    nrio_page_in_block_mask = pages_per_block - 1;
    nrio_zone_count = blocks >> 6;
    nrio_sectors_per_block_shift = pages_per_block_shift;
    nrio_block_count = blocks;
    nrio_nand_data_base = data_base;
    // 'blocks' comes from the NAND ID. The FTL table's entry count
    // below can be smaller and is not an upper bound on its addresses.
    nrio_nand_end = data_base + (u32)blocks * block_size;

    for (u8 *p = nrio_zone_free_cursor; p != nrio_zone_free_cursor + 256; ++p) {
        *p = 0;
    }
    nrio_physical_block_table = nrio_zone_zero_physical;
    u16 physical_blocks = 0;
    // Search only the final MiB of the reserved area for a usable FTL table.
    nrio_block_table_address = data_base - 0x100000;
    while (nrio_block_table_address < data_base && nrio_find_block_table()) {
        // The last entry of the on-flash table supplies its physical block count.
        nrio_current_zone = 511;
        nrio_physical_block_table[63] = ~0u;
        nrio_load_physical_block_table();
        if (nrio_bus_fault) return -1;
        u32 count = nrio_physical_block_table[63];
        if (validate_block_table(count, blocks)) {
            physical_blocks = (u16)count;
            break;
        }
        if (nrio_bus_fault) return -1;
        nrio_block_table_address += block_size;
    }
    if (!physical_blocks) return -1;
    u16 zones = physical_blocks >> 6;
    // Count 62 logical blocks per complete zone, minus the reserved logical prefix.
    nrio_sector_capacity =
        ((u32)(zones * 62) << (nrio_sectors_per_block_shift + 2)) - nrio_sector_base;
    nrio_block_count = physical_blocks;
    nrio_initialize_zone_zero = 1;
    nrio_current_zone = 0;
    nrio_zone_count = zones;
    nrio_load_zone();
    return nrio_sector_capacity ? 0 : -1;
}
