#ifndef NRIO_FTL_MAPPING_H
#define NRIO_FTL_MAPPING_H

#include "../nrio.h"

/* Internal block translation and allocation shared by the FTL modules. */
int nrio_init_nand_geometry(u32 block_size, u16 blocks, u32 data_base, u32 mode);
void nrio_load_zone(void);
bool nrio_lookup_mapped_sector(u32 sector, u32 *address);
void nrio_load_physical_block_table(void);
void nrio_clear_block_map(void);
u8 nrio_classify_physical_block(u8 block);
u8 nrio_find_free_block(void);
u8 nrio_allocate_free_block(void);
u8 nrio_check_spare_markers(void);
void nrio_set_spare_markers(void);
unsigned nrio_write_page_marker(u32 page);
u32 nrio_retry_block_erase(u32 block);
u32 nrio_replace_pending_block(void);
u32 nrio_release_block(u8 block);
void nrio_commit_pending_block(void);
int nrio_write_sector_with_mapping(void);
void nrio_read_sector_with_mapping(void);
bool nrio_reload_validated_table(void);

#endif
