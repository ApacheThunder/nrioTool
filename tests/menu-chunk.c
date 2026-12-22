#include <assert.h>
#include <stdio.h>
#include "ftl/state.h"
#include "ftl/mapping.h"
#include "ftl/zone_math.h"
#include "../arm9/source/cart/menu-chunk.h"

// Use the production lookup with a preloaded zone. The loader and writes
// are not needed in this test.
static u32 table[64];
static u8 logical[64];
int main(void) {
    const u32 lba=0x4600;
    nrio_logical_block_map=logical;
    nrio_physical_block_table=table;
    nrio_sector_capacity=0x200000;
    nrio_nand_data_base=0x1000000;
    for (unsigned shift=6;shift<=7;shift++) {
        nrio_sectors_per_block_shift=shift;
        nrio_pages_per_block=1u<<shift;
        nrio_page_in_block_mask=nrio_pages_per_block-1;
        u32 block=lba>>(shift+2);
        nrio_current_zone=nrio_zone_for_block(block);
        u8 index=nrio_block_in_zone(block,nrio_current_zone);
        logical[index]=nrio_old_physical_block=2;
        nrio_pending_physical_block=3;
        table[2]=70;
        table[3]=79;
        u32 at,failed;
        nrio_pending_logical_block=255;
        assert(!nrio_menu_chunk(lba,32,&at,nrio_lookup_mapped_sector,&failed));
        u32 old=at;
        nrio_cached_logical_page=42;
        nrio_current_zone++;
        assert(!nrio_menu_chunk(lba,32,&at,nrio_lookup_mapped_sector,&failed));
        assert(at==old && nrio_cached_logical_page==UINT32_MAX);
        nrio_pending_logical_block=index;
        for (unsigned pages=0;pages<=nrio_pages_per_block;pages++) {
            nrio_pending_page_count=pages;
            const char *error=nrio_menu_chunk(lba,32,&at,nrio_lookup_mapped_sector,&failed);
            if (pages && pages<8) assert(error && failed==lba+4*pages);
            else assert(!error && at==old+(pages?9u<<(shift+11):0));
        }
        nrio_pending_page_count=1;
        assert(!nrio_menu_chunk(lba,4,&at,nrio_lookup_mapped_sector,&failed));
        assert(nrio_menu_chunk(lba,5,&at,nrio_lookup_mapped_sector,&failed));
        nrio_pending_physical_block=255;
        assert(nrio_menu_chunk(lba,32,&at,nrio_lookup_mapped_sector,&failed));
        nrio_pending_logical_block=255;
        assert(nrio_menu_chunk(lba+1,32,&at,nrio_lookup_mapped_sector,&failed));
        logical[index]=255;
        assert(nrio_menu_chunk(lba,32,&at,nrio_lookup_mapped_sector,&failed));
    }
    puts("PASS 0x4600, 64/128 page blocks, pending boundaries, split, unaligned and absent mappings");
}
