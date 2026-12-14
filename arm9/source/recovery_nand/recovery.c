#include <stddef.h>
#include "raw_nand.h"
#include "banner_plan.h"
#include "recovery.h"
#include "udisk/runtime.h"

static struct nand_geometry geometry;
static enum nrio_raw_mode active_mode;
static bool mode_locked;
static u8 *workspace;
static struct nrio_raw_write_error write_error;

static bool spare_view(void)
{
    return active_mode == NRIO_RAW_SPARE_READ || active_mode == NRIO_RAW_SPARE_WRITE;
}

static u32 visible_sectors(void)
{
    return spare_view() ? geometry.sectors / (SECTORS_PER_PAGE * SPARES_PER_SECTOR) : geometry.sectors;
}

static bool writable_mode(void)
{
    if (active_mode == NRIO_RAW_BANNER_WRITE) return banner_is_armed();
    return active_mode >= NRIO_RAW_MAIN_PROTECTED;
}

bool nrio_recovery_startup(void)
{
    // The ROM owns Slot-1 directly, including after a RAM-based launch.
    sysSetCardOwner(BUS_OWNER_ARM9);
    discard_live_safe_mode();
    active_mode = NRIO_RAW_MAIN_READ;
    mode_locked = false;
    workspace = NULL;
    write_error.stage = NRIO_RAW_WRITE_NONE;
    write_error.page = 0;
    write_error.detail = 0;
    return nand_probe(&geometry);
}

uint32_t nrio_recovery_last_probe_id(void)
{
    return geometry.id;
}

const char *nrio_recovery_probe_stage(void)
{
    return nand_probe_id_stage();
}

void nrio_recovery_shutdown(void)
{
    geometry.sectors = 0;
    workspace = NULL;
    discard_live_safe_mode();
}

bool nrio_recovery_select_mode(enum nrio_raw_mode mode)
{
    if (!geometry.sectors || mode_locked ||
        ((unsigned)mode > NRIO_RAW_SAFE_MODE_INSTALL && mode != NRIO_RAW_SD_BANNER_INSTALL &&
         mode != NRIO_RAW_SD_BLOCK0_RESTORE && mode != NRIO_RAW_SD_REGION_INSTALL &&
         mode != NRIO_RAW_SD_FORCE_BLOCK0) ||
        (mode == NRIO_RAW_BANNER_WRITE && !banner_is_armed())) return false;
    active_mode = mode;
    mode_locked = true;
    return true;
}

bool nrio_recovery_get_info(struct nrio_raw_info *info)
{
    if (!geometry.sectors || !info) return false;
    info->sectors = visible_sectors();
    info->workspace_bytes = writable_mode() ? geometry.pages_per_block * PAGE_RECORD_SIZE : 0;
    info->nand_id = geometry.id;
    return true;
}

static bool read_ftl_table_page(uint32_t page, uint8_t data[PAGE_SIZE])
{
    uint8_t spare[SPARE_SIZE];
    if (!nand_load_page(page, true) || !nand_read_spare(spare)) return false;
    const unsigned markers = (spare[7] == 0xab) + (spare[11] == 0xab) + (spare[15] == 0xab);
    if (markers < 2 || (spare[0] != 0x55 && spare[2] != 0x55) ||
        (spare[1] != 0xaa && spare[3] != 0xaa)) return false;
    return nand_read_main(page * SECTORS_PER_PAGE, SECTORS_PER_PAGE, data);
}

static uint32_t ftl_decode_address(const uint8_t *entry)
{
    return (uint32_t)entry[0] << 24 | (uint32_t)entry[1] << 16;
}

static bool verify_ftl_table(uint32_t address, uint32_t data_base, uint32_t erase_bytes)
{
    const uint32_t first = address / PAGE_SIZE;
    const uint32_t last = first + UDISK_FTL_TABLE_BYTES / PAGE_SIZE - 1;
    uint8_t data[PAGE_SIZE], seen[UDISK_FTL_BAD_BITMAP_BYTES] = {0};
    if (!read_ftl_table_page(last, data)) return false;
    const uint32_t limit = ftl_decode_address(data + PAGE_SIZE - 2);
    if (limit <= data_base || limit % erase_bytes ||
        limit / SECTOR_SIZE > geometry.sectors) return false;

    const uint32_t blocks = (limit - data_base) / erase_bytes;
    const uint32_t entries = blocks / 64 * 64;
    if (entries < 64 || blocks > sizeof(seen) * 8) return false;
    for (uint32_t i = 0; i < entries; ++i) {
        const uint32_t offset = i * 2;
        if (!(offset % PAGE_SIZE) &&
            !read_ftl_table_page(first + offset / PAGE_SIZE, data)) return false;
        const uint32_t mapped = ftl_decode_address(data + offset % PAGE_SIZE);
        if (mapped < data_base || mapped >= limit || mapped % erase_bytes) return false;
        const uint32_t block = (mapped - data_base) / erase_bytes;
        const uint8_t bit = (uint8_t)(1u << (block % 8));
        if (seen[block / 8] & bit) return false;
        seen[block / 8] |= bit;
    }
    return true;
}

bool nrio_recovery_verify_udisk_reservation(uint32_t end)
{
    if (!geometry.sectors || end > 0x140000 ||
        (geometry.pages_per_block != 64 && geometry.pages_per_block != 128)) return false;
    // Inspect the same on-flash physical table the stock FTL uses.
    // This proof needs no FAT mount or second card initialization.
    const uint32_t erase_bytes = geometry.pages_per_block * PAGE_SIZE;
    const uint32_t data_base = erase_bytes * 64;
    struct udisk_ftl_metadata meta;
    if (!udisk_ftl_metadata_ranges(data_base, erase_bytes, &meta) ||
        end > meta.bad_block_begin || data_base / SECTOR_SIZE >= geometry.sectors)
        return false;
    for (uint32_t address = meta.physical_table_begin; address < data_base; address += erase_bytes)
        if (verify_ftl_table(address, data_base, erase_bytes)) return true;
    return false;
}

bool nrio_recovery_bind_workspace(void *buffer, uint32_t size)
{
    if (!geometry.sectors || !writable_mode() || !buffer || (uintptr_t)buffer % 4 ||
        size < geometry.pages_per_block * PAGE_RECORD_SIZE) return false;
    workspace = buffer;
    return true;
}

void nrio_recovery_get_write_error(struct nrio_raw_write_error *error)
{
    *error = write_error;
}

bool nrio_recovery_prepare_safe_mode(uint32_t sectors[2])
{
    if (active_mode != NRIO_RAW_SAFE_MODE_INSTALL || !workspace || !sectors ||
        nrio_recovery_safe_mode_ready() || write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return prepare_live_safe_mode(geometry.pages_per_block, workspace, &write_error, sectors);
}

bool nrio_recovery_install_safe_mode(void)
{
    if (active_mode != NRIO_RAW_SAFE_MODE_INSTALL || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return restore_safe_mode(geometry.pages_per_block, workspace, &write_error);
}

bool nrio_recovery_prepare_sd_banner(const uint8_t banner[2048])
{
    if (active_mode != NRIO_RAW_SD_BANNER_INSTALL || !workspace || !banner ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return prepare_sd_banner(geometry.pages_per_block, workspace, banner, &write_error);
}

bool nrio_recovery_prepare_banner_spare_restore(void)
{
    if (active_mode != NRIO_RAW_SD_BANNER_INSTALL || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return prepare_banner_spare_restore(geometry.pages_per_block, workspace, &write_error);
}

bool nrio_recovery_install_sd_banner(void)
{
    if (active_mode != NRIO_RAW_SD_BANNER_INSTALL || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return install_sd_banner(geometry.pages_per_block, workspace, &write_error);
}

bool nrio_recovery_prepare_block0_restore(const void *backup, uint32_t bytes)
{
    if (active_mode != NRIO_RAW_SD_BLOCK0_RESTORE || !workspace || !backup ||
        bytes != geometry.pages_per_block * PAGE_RECORD_SIZE ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return prepare_block0_restore(geometry.pages_per_block, workspace, backup, &write_error);
}

bool nrio_recovery_install_block0_restore(void)
{
    if (active_mode != NRIO_RAW_SD_BLOCK0_RESTORE || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return install_block0_restore(geometry.pages_per_block, workspace, &write_error);
}

bool nrio_recovery_force_block0(uint8_t *records, uint32_t bytes,
                                uint32_t main_pages, bool has_spare)
{
    const uint32_t span = nrio_force_restore_pages(geometry.pages_per_block, main_pages);
    if (!span || span > geometry.sectors / SECTORS_PER_PAGE || active_mode != NRIO_RAW_SD_FORCE_BLOCK0 ||
        !records || bytes != span * PAGE_RECORD_SIZE || (!main_pages && !has_spare) ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return force_restore_block0(geometry.pages_per_block, records, main_pages, has_spare,
                                &write_error);
}

enum nrio_main_marker_status nrio_recovery_probe_main_marker(void *records, uint32_t bytes)
{
    if (active_mode != NRIO_RAW_MAIN_READ || !geometry.sectors ||
        !records || bytes < NRIO_MAIN_MARKER_PROBE_PAGES * PAGE_RECORD_SIZE)
        return NRIO_MARKER_READ_ERROR;
    struct nrio_raw_write_error error;
    if (!read_block_snapshot(0, NRIO_MAIN_MARKER_PROBE_PAGES, records, &error))
        return NRIO_MARKER_READ_ERROR;
    return nrio_classify_main_marker(records);
}

bool nrio_recovery_prepare_main_marker(void)
{
    if (active_mode != NRIO_RAW_SD_BLOCK0_RESTORE || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return prepare_main_marker(geometry.pages_per_block, workspace, &write_error);
}

bool nrio_recovery_install_main_marker(void)
{
    if (active_mode != NRIO_RAW_SD_BLOCK0_RESTORE || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return install_main_marker(geometry.pages_per_block, workspace, &write_error);
}

bool nrio_recovery_repair_table(const struct nrio_raw_table_plan *plan)
{
    if (active_mode != NRIO_RAW_TABLE_REPAIR || !plan || !workspace ||
        write_error.stage != NRIO_RAW_WRITE_NONE) return false;
    return restore_boot_table(plan, geometry.pages_per_block, workspace, &write_error);
}

static bool valid_range(u32 sector, u32 count)
{
    u32 limit = visible_sectors();
    return sector < limit && count <= limit - sector;
}

bool nrio_recovery_read(uint32_t sector, uint32_t count, void *buffer)
{
    if (!buffer || !valid_range(sector, count)) return false;
    mode_locked = true;
    if (!spare_view()) return nand_read_main(sector, count, buffer);

    u8 *output = buffer;
    u32 page = sector * SPARES_PER_SECTOR;
    for (u32 i = 0; i < count * SPARES_PER_SECTOR; ++i) {
        if (!nand_load_page(page + i, true) || !nand_read_spare(output)) return false;
        output += SPARE_SIZE;
    }
    return true;
}

bool nrio_recovery_write(uint32_t sector, uint32_t count, const void *buffer)
{
    if (!workspace || !writable_mode() || write_error.stage != NRIO_RAW_WRITE_NONE ||
        !buffer || !valid_range(sector, count) || active_mode >= NRIO_RAW_TABLE_REPAIR) return false;
    // Erasing to update any page of block zero would also erase the boot pages.
    if (active_mode == NRIO_RAW_MAIN_PROTECTED && count && sector < geometry.pages_per_block * SECTORS_PER_PAGE)
        return false;
    if (active_mode == NRIO_RAW_BANNER_WRITE && (sector != BANNER_LBA || count != SECTORS_PER_PAGE))
        return false;
    return restore_sectors(sector, count, buffer, geometry.pages_per_block, workspace, &write_error, active_mode);
}

uint32_t nrio_recovery_pages_per_block(void)
{
    return geometry.sectors ? geometry.pages_per_block : 0;
}

static bool valid_block(uint32_t lba)
{
    uint32_t sectors = geometry.pages_per_block * SECTORS_PER_PAGE;
    return active_mode == NRIO_RAW_SD_REGION_INSTALL && workspace && sectors &&
           !(lba % sectors) && valid_range(lba, sectors) && !write_error.stage;
}

uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *data, size_t size);

uint32_t nrio_recovery_planned_crc(void)
{
    return nrio_update_crc32(UINT32_MAX, workspace, geometry.pages_per_block * PAGE_RECORD_SIZE);
}

bool nrio_recovery_restore_session_block(uint32_t lba, const uint8_t *backup, uint32_t current_crc)
{
    return valid_block(lba) && backup &&
           restore_session_block(lba / SECTORS_PER_PAGE, geometry.pages_per_block, workspace,
                                 backup, current_crc, &write_error);
}

bool nrio_recovery_read_snapshot(uint32_t lba, void *snapshot, uint32_t bytes)
{
    return snapshot && valid_block(lba) && bytes == geometry.pages_per_block * PAGE_RECORD_SIZE &&
           read_block_snapshot(lba / SECTORS_PER_PAGE, geometry.pages_per_block, snapshot, &write_error);
}

bool nrio_recovery_repair_boot_tail(const void *snapshot, bool install, bool *needed)
{
    return valid_block(0) && repair_boot_tail(geometry.pages_per_block, workspace,
                                             snapshot, install, needed, &write_error);
}

bool nrio_recovery_patch_snapshot(uint32_t lba, const void *snapshot,
                                  const struct nrio_sector_patch *patches, uint32_t count,
                                  bool install, bool leave_padding_erased)
{
    if (!snapshot || !patches || !count || (leave_padding_erased && lba)) return false;
    if (leave_padding_erased && !install) {
        uint32_t offset = NRIO_RAW_SNAPSHOT_OFFSET(write_error.detail);
        if (active_mode != NRIO_RAW_SD_REGION_INSTALL ||
            write_error.stage != NRIO_RAW_WRITE_SNAPSHOT_READBACK ||
            write_error.page != NRIO_RAW_PADDING_PAGE ||
            offset < PAGE_SIZE / 2 || offset >= PAGE_SIZE) return false;
        write_error.stage = NRIO_RAW_WRITE_NONE;
    }
    if (!valid_block(lba)) return false;
    uint32_t limit = lba + geometry.pages_per_block * SECTORS_PER_PAGE;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t target = patches[i].lba;
        if (!patches[i].data || target < lba || target >= limit || (i && patches[i-1].lba >= target) ||
            (leave_padding_erased && target / SECTORS_PER_PAGE == NRIO_RAW_PADDING_PAGE))
            return false;
    }
    return patch_block_snapshot(lba / SECTORS_PER_PAGE, geometry.pages_per_block, workspace,
                                snapshot, patches, count, install, leave_padding_erased, &write_error);
}

bool nrio_recovery_patch_udisk_snapshot(uint32_t lba, const void *snapshot,
                                        const struct nrio_sector_patch *patches, uint32_t count,
                                        bool install)
{
    if (!snapshot || !patches || !valid_block(lba)) return false;
    return patch_udisk_block_snapshot(lba / SECTORS_PER_PAGE, geometry.pages_per_block,
                                      workspace, snapshot, patches, count, install, &write_error);
}
