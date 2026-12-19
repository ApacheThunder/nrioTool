#include "state.h"
#include "mapping.h"
#include "zone_math.h"
#include "../nand/page.h"
#include "../nand/checked_read.h"

#ifdef ARM9
#include "../../source/file-browser/copy-index.h"
#endif
bool nrio_browser_ecc;
struct nrio_read_stats nrio_reads;

/* A NAND page holds four sectors. Resolve the page and load spare once,
 * then use its selected row for each raw sector read. */
void nrio_read_sector_with_mapping(void)
{
    u32 sector = nrio_current_sector + nrio_sector_base;
    if (nrio_current_sector >> 2 != nrio_cached_logical_page) {
        u32 page = sector >> 2;
        nrio_cached_logical_page = nrio_current_sector >> 2;
        u8 page_in_block = page & nrio_page_in_block_mask;
        u32 block = page >> nrio_sectors_per_block_shift;
        u16 zone = nrio_zone_for_block(block);
        u8 block_in_zone = nrio_block_in_zone(block, zone);
        if (nrio_current_zone != zone) {
            nrio_current_zone = zone;
            nrio_load_zone();
            if (!nrio_sector_capacity) return;
        }

        u8 physical = nrio_logical_block_map[block_in_zone];
        // Read written pages from the replacement and untouched pages from the old block.
        if (nrio_pending_logical_block == block_in_zone) {
            if (page_in_block >= nrio_pending_page_count) {
                physical = nrio_old_physical_block;
            } else {
                nrio_select_physical_page(nrio_pending_physical_block, page_in_block);
                goto read_page;
            }
        }
        if (physical == 0xff) {
            nrio_select_physical_page(nrio_find_free_block(), 0);
        } else {
            nrio_select_physical_page(physical, page_in_block);
        }
read_page:
        nrio_page_operation(NRIO_PAGE_READ_SPARE);
    }
    nrio_sector_in_page = sector & 3;
    if (nrio_bus_fault) return;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        nrio_page_operation(NRIO_PAGE_READ_RAW_SECTOR);
        if (nrio_bus_fault || !nrio_browser_ecc) return;
        int status = nrio_check_sector(nrio_read_buffer, nrio_spare + 16 * nrio_sector_in_page);
        if (!attempt) ++nrio_reads.checked;
        else ++nrio_reads.retries;
        if (status < 3) {
#ifdef ARM9
            if (nrio_observer.count)
                copy_observe(&nrio_observer,nrio_current_sector,
                    nrio_nand_address+nrio_sector_in_page*512, status || attempt);
#endif
            if (status == 1) ++nrio_reads.corrected;
            if (status == 2) ++nrio_reads.code_bits;
            return;
        }
        // Repeat the NAND page selection, including its spare codes.
        if (attempt < 2) {
            nrio_page_operation(NRIO_PAGE_READ_SPARE);
            if (nrio_bus_fault) return;
        }
    }
    ++nrio_reads.failed;
    nrio_latch_bus_fault();
}
