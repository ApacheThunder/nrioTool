#include "state.h"
#include "mapping.h"
#include "../nand/page.h"
/* The spare area carries the page signature, logical block marker, and ECC.
 * Keep redundant copies of the block marker at offsets 7, 11, and 15. */
void nrio_set_spare_markers(void)
{
    u8 *spare = nrio_spare;
    u8 marker = spare[11];
    ((volatile u8 *)spare)[7] = marker;
    ((volatile u8 *)spare)[2] = 0x55;
    ((volatile u8 *)spare)[3] = 0xaa;
    ((volatile u8 *)spare)[0] = 0x55;
    ((volatile u8 *)spare)[1] = 0xaa;
    ((volatile u8 *)spare)[15] = marker;
}

unsigned nrio_write_page_marker(u32 page)
{
    nrio_spare[11] = nrio_pending_logical_block;
    nrio_select_physical_page(nrio_pending_physical_block, page);
    nrio_set_spare_markers();
    nrio_page_operation(NRIO_PAGE_WRITE_MARKER_PAGE);
    return nrio_decode_nand_status();
}

u32 nrio_retry_block_erase(u32 block)
{
    u8 attempts = 2;
    u32 status;
    do {
        nrio_select_physical_page(block, 0);
        nrio_page_operation(NRIO_PAGE_ERASE_BLOCK);
        status = nrio_decode_nand_status();
        --attempts;
        if (status == 0) {
            break;
        }
    } while (attempts != 0xff);
    return status;
}

static inline void repair_block_marker(void)
{
    if (nrio_spare[11] != nrio_spare[15] && nrio_spare[7] == nrio_spare[15]) {
        nrio_spare[11] = nrio_spare[7];
    }
}

/* Check and reconcile redundant markers in RAM. No repair is written here. */
u8 nrio_check_spare_markers(void)
{
    if (nrio_spare[0] == 0xff && nrio_spare[2] == 0xff) {
        repair_block_marker();
        if (nrio_spare[11] != 0xff) {
            return 0xfe;
        }
        return 0xff;
    }
    if (nrio_spare[0] != 0x55 && nrio_spare[2] != 0x55) {
        return 0xfe;
    }
    if (nrio_spare[1] != 0xaa && nrio_spare[3] != 0xaa) {
        return 0xfe;
    }
    repair_block_marker();
    if (nrio_spare[11] == 0xff) {
        return 0xfe;
    }

    for (u8 offset = 0; offset != 64; offset += 16) {
        if (nrio_spare[offset | 8] != nrio_spare[offset | 12] &&
            nrio_spare[offset | 4] == nrio_spare[offset | 12]) {
            nrio_spare[offset | 8] = nrio_spare[offset | 4];
        }
        if (nrio_spare[offset | 9] != nrio_spare[offset | 13] &&
            nrio_spare[offset | 5] == nrio_spare[offset | 13]) {
            nrio_spare[offset | 9] = nrio_spare[offset | 5];
        }
        if (nrio_spare[offset | 10] != nrio_spare[offset | 14] &&
            nrio_spare[offset | 6] == nrio_spare[offset | 14]) {
            nrio_spare[offset | 10] = nrio_spare[offset | 6];
        }
    }
    return 0;
}

/* Decode one zone from the on-flash table. Entries are big-endian 16-bit
 * offsets in 64 KiB units. Convert them to block indices relative to data base. */
void nrio_load_physical_block_table(void)
{
    nrio_set_nand_address(nrio_block_table_address + ((nrio_current_zone >> 4) << 11));
    nrio_page_operation(NRIO_PAGE_READ_SPARE);
    if (nrio_bus_fault) return;
    if (nrio_check_spare_markers() == 0 && nrio_spare[11] == 0xab) {
        nrio_sector_in_page = (nrio_current_zone & 15) >> 2;
        nrio_page_operation(NRIO_PAGE_STAGE_SECTOR);
        if (nrio_bus_fault) return;

        u32 *blocks = nrio_physical_block_table;
        const u16 *encoded = nrio_page_buffer + (nrio_current_zone & 15) * 64;
        unsigned i = 0;
        do {
            u16 entry = encoded[i];
            u32 offset = (u32)(u16)((entry >> 8) | (entry << 8)) << 16;
            const u32 erase_size = (u32)nrio_pages_per_block << 11;
            blocks[i] = offset < nrio_nand_data_base || (offset & (erase_size - 1)) ?
                        ~0u : (offset - nrio_nand_data_base) / erase_size;
        } while (++i != 64);
    }
}

bool nrio_reload_validated_table(void)
{
    if (nrio_current_zone < nrio_zone_count) {
        for (unsigned i = 0; i < 64; ++i) nrio_physical_block_table[i] = ~0u;
        nrio_load_physical_block_table();
        bool complete = true;
        for (unsigned i = 0; i < 64; ++i)
            if (nrio_physical_block_table[i] == ~0u) { complete = false; break; }
        if (complete && nrio_map_fingerprint(nrio_physical_block_table) ==
                        nrio_zone_map_fingerprints[nrio_current_zone]) return true;
    }
    /* Stop serving requests until a fresh startup can validate the map. */
    nrio_sector_capacity = 0;
    return false;
}

/* Compare first and last page markers to distinguish mapped, free, and
 * unfinished blocks. Also reject malformed markers and unusable blocks. */
u8 nrio_classify_physical_block(u8 block)
{
    u8 retry = 2;
    do {
        nrio_select_physical_page(block, 0);
        nrio_page_operation(NRIO_PAGE_READ_PAGE_MARKER);
        if (nrio_bus_fault) return 0xfe;
        if (nrio_check_spare_markers() == 0xfe) {
            continue;
        }
        u8 first_marker = nrio_spare[11];
        nrio_select_physical_page(block, nrio_page_in_block_mask);
        nrio_page_operation(NRIO_PAGE_READ_PAGE_MARKER);
        if (nrio_bus_fault) return 0xfe;
        if (nrio_check_spare_markers() == 0xfe) {
            continue;
        }
        u8 last_marker = nrio_spare[11];
        if ((first_marker >= 62 && first_marker != 0xff) ||
            (last_marker >= 62 && last_marker != 0xff)) return 0xfe;
        if (first_marker == last_marker) {
            if (first_marker != 0xff) {
                nrio_logical_block_map[first_marker] = block;
                return 0;
            }
        } else {
            if (last_marker != 0xff) {
                return 0xfe;
            }
            if (nrio_pending_physical_block == 0xff) {
                nrio_pending_logical_block = first_marker;
                nrio_pending_physical_block = block;
                return 0xfa;
            }
            /* A read-only mount must not clean up duplicate pending blocks. */
            return 0xfe;
        }
        return 0xff;
    } while (--retry != 0xff);
    return 0xfe;
}
