#include <nds/ndstypes.h>
#include "state.h"

// ARM9-owned workspace. libnds clears .sbss before main, and the
// FTL rebuilds its mount state on each startup without clearing live data.

DTCM_BSS u32 nrio_nand_address;
DTCM_BSS u16 nrio_block_count;
DTCM_BSS u8 nrio_zero_pending_logical;
DTCM_BSS u8 nrio_physical_block_cursor;
DTCM_BSS const u8 *nrio_write_buffer;
DTCM_BSS u8 nrio_first_cache_free[64];
DTCM_BSS u32 nrio_sector_capacity;
DTCM_BSS u8 nrio_new_sector_request;
DTCM_BSS u32 *nrio_physical_block_table;
DTCM_BSS u32 nrio_logical_block_index;
DTCM_BSS u8 nrio_second_pending_logical;
DTCM_BSS u16 nrio_first_cached_zone;
DTCM_BSS u8 nrio_first_pending_logical;
DTCM_BSS u16 nrio_zone_count;
DTCM_BSS u16 nrio_current_zone;
DTCM_BSS u8 nrio_old_physical_block;
DTCM_BSS u8 nrio_second_cache_mapping[64];
DTCM_BSS u8 nrio_pending_page_count;
DTCM_BSS u8 nrio_zero_pending_pages;
DTCM_BSS u8 *nrio_free_block_table;
DTCM_BSS u32 nrio_nand_data_base;
DTCM_BSS u32 nrio_nand_end;
DTCM_BSS u8 nrio_first_old_physical;
DTCM_BSS u8 nrio_initialize_zone_zero;
DTCM_BSS u8 nrio_pages_per_block;
DTCM_BSS u8 nrio_zone_free_cursor[0x100];
DTCM_BSS u32 nrio_first_cache_physical[64];
// The Slot-1 spare transfer reads and writes whole words.
DTCM_BSS u8 nrio_spare[0x40] ALIGN(4);
DTCM_BSS u8 nrio_nonzero_zone_active;
DTCM_BSS u32 nrio_current_sector;
DTCM_BSS u8 nrio_sector_in_current_page;
DTCM_BSS u16 nrio_zone_index;
DTCM_BSS u32 nrio_zone_zero_physical[64];
DTCM_BSS u8 nrio_second_pending_pages;
DTCM_BSS u8 nrio_zero_pending_physical;
DTCM_BSS u32 nrio_second_cache_physical[64];
DTCM_BSS u8 nrio_second_old_physical;
DTCM_BSS u8 nrio_block_in_current_zone;
DTCM_BSS u32 nrio_sector_base;
DTCM_BSS u8 *nrio_read_buffer;
DTCM_BSS u8 nrio_second_cache_free[64];
// The map decoder uses halfwords, but the NAND FIFO fills this buffer in words.
DTCM_BSS u16 nrio_page_buffer[1024] ALIGN(4);
DTCM_BSS u8 nrio_first_cache_mapping[64];
DTCM_BSS u8 nrio_page_in_current_block;
DTCM_BSS u8 *nrio_logical_block_map;
DTCM_BSS u8 nrio_page_in_block_mask;
DTCM_BSS u16 nrio_second_cached_zone;
DTCM_BSS u8 nrio_second_pending_physical;
DTCM_BSS u8 nrio_zone_zero_mapping[64];
DTCM_BSS u8 nrio_zero_old_physical;
DTCM_BSS u8 nrio_sector_in_page;
DTCM_BSS u8 nrio_zone_zero_free[64];
DTCM_BSS u32 nrio_sector_count;
DTCM_BSS u8 nrio_sectors_per_block_shift;
DTCM_BSS u8 nrio_pending_physical_block;
DTCM_BSS u8 nrio_first_pending_pages;
DTCM_BSS u8 nrio_pending_logical_block;
DTCM_BSS u8 nrio_second_cache_active;
DTCM_BSS u8 nrio_first_pending_physical;
DTCM_BSS u32 nrio_block_table_address;

DTCM_BSS u32 nrio_cached_logical_page;

DTCM_BSS u32 nrio_zone_map_fingerprints[256];
DTCM_BSS u32 nrio_bus_fault;
DTCM_BSS u32 nrio_scratch[130];
