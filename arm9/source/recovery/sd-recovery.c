#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <nds.h>

#include "cart/slot1-watch.h"
#include "region-recovery.h"
#include "udisk/menu/udisk-setup.h"
#include "recovery-ui.h"
#include "diagnostics/boot-report.h"
#include "ui/button-legend.h"
#include "ui/ui.h"
#include "diagnostics/fireline-layout.h"
#include "boot-spare.h"
#include "diagnostics/c1-diagnostics.h"
#include "cart/cart-probe.h"
#include "cold-recovery.h"
#include "block0-backup-check.h"
#include "dump-cart/rom-dump-ui.h"
#include "recovery_nand/raw_nand.h"

enum { SECTOR = 512, PAGE = 2048, SPARE = 64, MAP_BLOCK = 0x4000, BACKUP_LIMIT = 1000 };
static const char backup_tag[8] = "NRIOB01";
static const uint32_t anchor_lbas[] = {0x40000 / SECTOR, 0x80000 / SECTOR};

struct backup_info {
    char tag[8];
    uint32_t nand_id, pages, main_crc, spare_crc;
    uint8_t anchors[2][SECTOR];
};

static uint8_t restore_image[NRIO_RAW_WORKSPACE_BYTES];
static uint32_t workspace[NRIO_RAW_WORKSPACE_BYTES / sizeof(uint32_t)];
static uint8_t page_data[PAGE];
static uint8_t spare_data[SECTOR];

static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool select_view(enum nrio_raw_mode mode, struct nrio_raw_info *info)
{
    return nrio_open_cart_view(mode, info);
}

static bool open_backup(const char *root, char *directory, char *main_path, char *spare_path)
{
    for (int i = 0; i < BACKUP_LIMIT; ++i) {
        snprintf(directory, 40, "%s/block0-%03d", root, i);
        if (mkdir(directory, 0777) == 0) {
            snprintf(main_path, 56, "%s/main.bin", directory);
            snprintf(spare_path, 56, "%s/spare.bin", directory);
            return true;
        }
        if (errno != EEXIST) return false;
    }
    return false;
}

uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (crc & 1 ? UINT32_C(0xedb88320) : 0);
    }
    return crc;
}

static bool read_anchors(uint8_t anchors[2][SECTOR])
{
    for (unsigned i = 0; i < 2; ++i) {
        if (!nrio_recovery_read(anchor_lbas[i], 1, anchors[i])) return false;
    }
    return true;
}

static bool informative_anchors(const uint8_t anchors[2][SECTOR])
{
    for (unsigned i = 0; i < 2; ++i) {
        for (unsigned j = 1; j < SECTOR; ++j) {
            if (anchors[i][j] != anchors[i][0]) return true;
        }
    }
    return false;
}

static bool write_chunk(FILE *file, const uint8_t *data, size_t size, uint32_t *crc)
{
    if (fwrite(data, 1, size, file) != size) return false;
    *crc = nrio_update_crc32(*crc, data, size);
    return true;
}

static bool save_backup_impl(const char *root, bool prepared, const struct nrio_raw_info *initial,
                             const uint8_t *records, uint8_t (*anchors)[SECTOR])
{
    struct backup_info info = {
        .nand_id = initial->nand_id,
        .pages = prepared ? nrio_recovery_backup_pages() : nrio_recovery_pages_per_block(),
        .main_crc = UINT32_MAX,
        .spare_crc = UINT32_MAX,
    };
    if (info.pages != 64 && info.pages != 128) return false;
    if (!read_anchors(info.anchors)) return false;
    if (anchors) {
        if (!informative_anchors(info.anchors)) return false;
        memcpy(anchors, info.anchors, sizeof(info.anchors));
    }
    memcpy(info.tag, backup_tag, sizeof(info.tag));

    char directory[40], main_path[56], spare_path[56], info_path[56];
    if (!open_backup(root, directory, main_path, spare_path)) return false;
    snprintf(info_path, sizeof(info_path), "%s/backup.info", directory);
    FILE *main = fopen(main_path, "wb");
    FILE *spare = fopen(spare_path, "wb");
    bool ok = main && spare;
    for (uint32_t i = 0; ok && i < info.pages; ++i) {
        if (records) {
            const uint8_t *record = records + i * (PAGE + SPARE);
            memcpy(page_data, record, PAGE);
            memcpy(spare_data, record + PAGE, SPARE);
        } else {
            ok = prepared ? nrio_recovery_copy_backup_page(i, page_data, spare_data)
                          : nrio_recovery_read(i * (PAGE / SECTOR), PAGE / SECTOR, page_data);
        }
        if (ok) ok = write_chunk(main, page_data, PAGE, &info.main_crc);
        if (ok && (prepared || records)) ok = write_chunk(spare, spare_data, SPARE, &info.spare_crc);
    }
    if (ok && !prepared && !records) {
        struct nrio_raw_info spare_info;
        ok = select_view(NRIO_RAW_SPARE_READ, &spare_info) && spare_info.nand_id == initial->nand_id &&
             nrio_recovery_pages_per_block() == info.pages;
        for (uint32_t i = 0; ok && i < info.pages * SPARE / SECTOR; ++i) {
            ok = nrio_recovery_read(i, 1, spare_data) &&
                 write_chunk(spare, spare_data, SECTOR, &info.spare_crc);
        }
    }
    if (main && fclose(main)) ok = false;
    if (spare && fclose(spare)) ok = false;
    FILE *metadata = ok ? fopen(info_path, "wb") : NULL;
    ok = metadata && fwrite(&info, 1, sizeof(info), metadata) == sizeof(info);
    if (metadata && fclose(metadata)) ok = false;
    if (ok) {
        uint32_t metadata_crc = nrio_update_crc32(UINT32_MAX, (const uint8_t *)&info, sizeof(info));
        ok = nrio_backup_check_file(main_path, info.pages * PAGE, info.main_crc, nrio_update_crc32) &&
             nrio_backup_check_file(spare_path, info.pages * SPARE, info.spare_crc, nrio_update_crc32) &&
             nrio_backup_check_file(info_path, sizeof(info), metadata_crc, nrio_update_crc32);
    }
    if (!ok) {
        remove(main_path);
        remove(spare_path);
        remove(info_path);
        rmdir(directory);
        return false;
    }
    printf("Saved block 0 to\n%s\n", directory);
    return true;
}

static bool save_backup(const char *root, bool prepared, const struct nrio_raw_info *initial)
{
    return save_backup_impl(root, prepared, initial, NULL, NULL);
}

static bool save_snapshot_block0(const char *root, const struct nrio_raw_info *info,
                                 const uint8_t *records)
{
    return save_backup_impl(root, false, info, records, NULL);
}

static void repair_boot_padding(const char *root, const struct nrio_raw_info *info)
{
    nrio_region_screen("Repair boot padding");
    if (!root) {
        puts("Need DSi SD or Slot-2 storage.\nNo NAND changes made.");
        return;
    }
    if (!nrio_recovery_read_snapshot(0, restore_image, info->workspace_bytes)) {
        nrio_show_write_error();
        return;
    }
    if (memcmp(restore_image, "gao", 4) ||
        !nrio_boot_tail_layout(restore_image + 0x400, nrio_inspect_primary_route(info->sectors))) {
        puts("Unrecognized boot layout.\nNo NAND changes made.");
        return;
    }
    bool needed;
    if (!nrio_recovery_repair_boot_tail(restore_image, false, &needed)) {
        puts("Stopped before erase.");
        nrio_show_write_error();
        return;
    }
    if (!needed) {
        puts("Page 0xF already reads as FF.\nNo NAND changes made.");
        return;
    }
    if (!save_snapshot_block0(root, info, restore_image)) {
        puts("Could not verify block-0 backup.\nNo NAND changes made.");
        return;
    }
    puts("Erase main bytes 0x7800-0x7FFF.\nKeep all spare bytes and other\nmain bytes in block 0.");
    if (!nrio_confirm_write()) return;
    struct nrio_raw_info after;
    const uint32_t pages = nrio_recovery_pages_per_block();
    if (!select_view(NRIO_RAW_SD_REGION_INSTALL, &after) ||
        after.nand_id != info->nand_id || after.sectors != info->sectors ||
        nrio_recovery_pages_per_block() != pages ||
        !nrio_recovery_bind_workspace(workspace, sizeof(workspace))) {
        puts("Cart changed or reads failed.\nNo NAND changes made.");
        return;
    }
    nrio_region_screen("Rewriting block 0");
    puts("Do not turn off the console.");
    if (nrio_recovery_repair_boot_tail(restore_image, true, &needed))
        puts(needed ? "Block 0 verified.\nRetry the original operation." : "Page no longer needs repair.");
    else
        nrio_show_write_error();
}

static int next_backup(const bool available[BACKUP_LIMIT], int index, int direction)
{
    for (unsigned i = 0; i < BACKUP_LIMIT; ++i) {
        index = (index + direction + BACKUP_LIMIT) % BACKUP_LIMIT;
        if (available[index]) return index;
    }
    return -1;
}

static int choose_capture(const char *root, const char *title, bool session)
{
    if (!root) return -1;
    const char *prefix = session ? "region-" : "block0-";
    const char *manifest = session ? "undo.bin" : "backup.info";
    DIR *directory = opendir(root);
    if (!directory) return -1;
    static bool available[BACKUP_LIMIT];
    memset(available, 0, sizeof(available));
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strlen(entry->d_name) != 10 || strncmp(entry->d_name, prefix, 7)) continue;
        const char *digits = entry->d_name + 7;
        if (digits[0] < '0' || digits[0] > '9' || digits[1] < '0' || digits[1] > '9' ||
            digits[2] < '0' || digits[2] > '9') continue;
        char path[48];
        snprintf(path, sizeof(path), "%s/%s%.3s/%s", root, prefix, digits, manifest);
        if (access(path, F_OK) == 0) available[atoi(digits)] = true;
    }
    closedir(directory);
    int index = next_backup(available, 0, -1);
    if (index < 0) {
        puts(session ? "No conversion sessions with undo." : "No restore-ready backups.\nUse Dump block 0 first.");
        return -1;
    }
    for (;;) {
        consoleClear();
        printf("%s\n\n%s%03d\n\n", title, prefix, index);
        nrio_button_legend("Left/Right Choose", "A Inspect  B Cancel");
        uint32_t down;
        do {
            swiWaitForVBlank();
            scanKeys();
            if (nrio_slot1_changed()) return -1;
            down = keysDown();
        } while (!(down & (KEY_A | KEY_B | KEY_LEFT | KEY_RIGHT)));
        if (down & KEY_B) return -1;
        if (down & KEY_A) return index;
        index = next_backup(available, index, (down & KEY_LEFT) ? -1 : 1);
    }
}

static int choose_backup(const char *root, const char *title)
{
    return choose_capture(root, title, false);
}

enum backup_result {
    BACKUP_VALID, BACKUP_MANIFEST_INVALID, BACKUP_CART_MISMATCH, BACKUP_FILE_INVALID,
    BACKUP_MAIN_CRC, BACKUP_SPARE_CRC, BACKUP_BOTH_CRC,
};

static bool read_backup_manifest(const char *root, int index, struct backup_info *info)
{
    char path[56];
    snprintf(path, sizeof(path), "%s/block0-%03d/backup.info", root, index);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    bool ok = fread(info, 1, sizeof(*info), file) == sizeof(*info) &&
              fgetc(file) == EOF && !ferror(file);
    if (fclose(file)) ok = false;
    return ok && !memcmp(info->tag, backup_tag, sizeof(info->tag)) &&
           (info->pages == 64 || info->pages == 128);
}

static const char *backup_route_label(uint32_t address)
{
    switch (address) {
        case 0x20000: return "safe area";
        case 0x40000: return "direct ROM area";
        case 0x80000: return "firmware area";
        case UINT32_MAX: return "erased";
        default: return "other/unknown";
    }
}

static void show_restore_identity(const struct nrio_raw_info *live, const struct backup_info *backup,
                                  const uint8_t *records, bool has_main)
{
    uint8_t sector[SECTOR];
    printf("Live  %08lX (%lu pages)\n", (unsigned long)live->nand_id,
           (unsigned long)nrio_recovery_pages_per_block());
    if (backup)
        printf("Image %08lX (%lu pages)\n", (unsigned long)backup->nand_id, (unsigned long)backup->pages);
    else if (has_main) puts("Image ID unknown (raw file).");
    if (has_main) {
        const uint32_t table_page = NRIO_RAW_PRIMARY_TABLE / PAGE;
        uint32_t address = word(records + table_page * (PAGE + SPARE));
        printf("Image map: %08lX\n%s\n", (unsigned long)address, backup_route_label(address));
    }
    if (nrio_recovery_read(NRIO_RAW_PRIMARY_TABLE / SECTOR, 1, sector))
        printf("Live map:  %08lX\n", (unsigned long)word(sector));
    else puts("Live map unreadable.");
}

static enum backup_result load_backup_image(const char *root, int index, const struct nrio_raw_info *live, uint32_t *bytes,
                              uint8_t anchors[2][SECTOR], struct backup_info *manifest)
{
    char path[56];
    struct backup_info info;
    if (!read_backup_manifest(root, index, &info)) return BACKUP_MANIFEST_INVALID;
    if (manifest) *manifest = info;
    bool ok;

    snprintf(path, sizeof(path), "%s/block0-%03d/main.bin", root, index);
    FILE *main = fopen(path, "rb");
    snprintf(path, sizeof(path), "%s/block0-%03d/spare.bin", root, index);
    FILE *spare = fopen(path, "rb");
    ok = main && spare;
    uint32_t main_crc = UINT32_MAX, spare_crc = UINT32_MAX;
    for (uint32_t i = 0; ok && i < info.pages; ++i) {
        uint8_t *record = restore_image + i * (PAGE + SPARE);
        ok = fread(record, 1, PAGE, main) == PAGE &&
             fread(record + PAGE, 1, SPARE, spare) == SPARE;
        if (ok) {
            main_crc = nrio_update_crc32(main_crc, record, PAGE);
            spare_crc = nrio_update_crc32(spare_crc, record + PAGE, SPARE);
        }
    }
    if (ok) ok = fgetc(main) == EOF && !ferror(main) && fgetc(spare) == EOF && !ferror(spare);
    if (main) fclose(main);
    if (spare) fclose(spare);
    *bytes = info.pages * (PAGE + SPARE);
    memcpy(anchors, info.anchors, sizeof(info.anchors));
    if (!ok) return BACKUP_FILE_INVALID;
    if (main_crc != info.main_crc && spare_crc != info.spare_crc) return BACKUP_BOTH_CRC;
    if (main_crc != info.main_crc) return BACKUP_MAIN_CRC;
    if (spare_crc != info.spare_crc) return BACKUP_SPARE_CRC;
    uint8_t current[2][SECTOR];
    if (info.nand_id != live->nand_id || info.pages != nrio_recovery_pages_per_block() ||
        !informative_anchors(info.anchors) || !read_anchors(current) ||
        memcmp(current, info.anchors, sizeof(current))) return BACKUP_CART_MISMATCH;
    return BACKUP_VALID;
}

static bool valid_sd_safe_mode(const struct nrio_raw_info *info, const uint32_t sectors[2], FILE *input)
{
    uint8_t table[SECTOR], live[SECTOR], replacement[SECTOR];
    if (!nrio_recovery_read(sectors[0], 1, live)) return false;
    uint32_t size = word(live + 0x80);
    uint32_t source = word(live + 0x30);
    if (size <= source || size > NRIO_RAW_TABLE_BYTES / 4 * MAP_BLOCK) return false;
    uint32_t table_lba = NRIO_RAW_PRIMARY_TABLE / SECTOR;
    uint32_t mapped = 0;
    for (uint32_t offset = 0; offset < size; offset += SECTOR) {
        if (offset % MAP_BLOCK == 0) {
            uint32_t entry = offset / MAP_BLOCK * 4;
            if (!nrio_recovery_read(table_lba + entry / SECTOR, 1, table)) return false;
            mapped = word(table + entry % SECTOR);
            if (mapped < MAP_BLOCK || mapped % MAP_BLOCK || mapped / SECTOR >= info->sectors)
                return false;
        }
        uint32_t lba = mapped / SECTOR + offset % MAP_BLOCK / SECTOR;
        uint32_t length = size - offset < SECTOR ? size - offset : SECTOR;
        if (fread(replacement, 1, length, input) != length) return false;
        if (offset == 0) {
            if (lba != sectors[0] || !nrio_recovery_check_safe_mode_header(replacement)) return false;
        } else if (offset == source) {
            if (lba != sectors[1] || !nrio_recovery_select_safe_mode_payload(replacement)) return false;
        } else if (!nrio_recovery_read(lba, 1, live) || memcmp(live, replacement, length)) {
            return false;
        }
    }
    // Raw ROM dumps can pad the used length to cartridge capacity.
    uint32_t padded_size = 0x20000;
    while (padded_size < size) padded_size *= 2;
    uint32_t padding = padded_size - size;
    int byte;
    while ((byte = fgetc(input)) != EOF) {
        if (byte != 0xff || !padding) return false;
        --padding;
    }
    return !ferror(input);
}

void nrio_region_screen(const char *heading)
{
    consoleClear();
    printf("%s\n\n", heading);
    swiWaitForVBlank();
}

static bool disk_panel_active, disk_result, safe_panels_enabled;
static char disk_title[64], disk_body[256];

void nrio_disk_panel(const char *title, const char *text, bool final)
{
    // Start the themed overlay only when the safe-mode planner provides
    // its own confirmation or result. Other routes keep the console UI.
    if (!disk_panel_active && safe_panels_enabled) {
        TopDebugOverlayBegin();
        disk_panel_active = true;
    }
    if (!disk_panel_active) return;
    snprintf(disk_title, sizeof disk_title, "%s", title);
    snprintf(disk_body, sizeof disk_body, "%s", text);
    disk_result = final;
    if (!final) OperationPage(false, disk_title, disk_body, "Keep power connected", NULL);
    SelectTopConsole();
}

bool nrio_confirm_write(void)
{
    // The action-specific warnings already occupy one screen. Leave them
    // in place throughout confirmation, including for block-0 recovery.
    if (!disk_panel_active)
        return nrio_udisk_confirm("Confirm NAND write",
                                  "!This changes the N-Card.\nReview the target below.\n"
                                  "Keep a backup of this cart.\nKeep power connected.\n"
                                  "Hold L and R, then press A.", "L + R + A   Write");
    OperationPage(false, disk_title, disk_body, "L + R + A   Write", "B   Cancel");
    SelectTopConsole();
    bool approved = nrio_wait_write_keys();
    if (approved) nrio_disk_panel("Rechecking firmware", "Checking the cart and backup.\nDo not remove either card.", false);
    else nrio_disk_panel("Cancelled", "Stopped before writing.", true);
    return approved;
}

bool nrio_confirm_padding_erase(void)
{
    TopDebugOverlayBegin();
    OperationPage(true, "Unstable NAND padding",
                  "!Leave page 0xE erased?\nThe reads disagree.\nThis applies only if you later\n"
                  "confirm the NAND write.", "A   Allow", "B   Cancel");
    bool allow = false;
    for (;;) {
        swiWaitForVBlank();
        if (nrio_slot1_changed()) break;
        scanKeys();
        uint32_t down = keysDown();
        if (down & KEY_B) break;
        if (down & KEY_A) { allow = true; break; }
    }
    TopDebugOverlayEnd();
    return allow;
}

void nrio_show_write_error(void)
{
    struct nrio_raw_write_error error;
    char message[128];
    nrio_recovery_get_write_error(&error);
    nrio_format_write_error(message, sizeof(message), &error);
    printf("%s", message);
}

static bool install_safe_mode(const char *root, const struct nrio_raw_info *info)
{
    uint32_t sectors[2];
    if (!nrio_recovery_prepare_safe_mode(sectors)) {
        puts("Unsupported stock safe-mode ROM.");
        nrio_show_write_error();
        return false;
    }
    char path[56];
    snprintf(path, sizeof(path), "%s/safe-mode.nds", root);
    FILE *input = fopen(path, "rb");
    if (input) {
        bool valid = valid_sd_safe_mode(info, sectors, input);
        if (fclose(input)) valid = false;
        if (!valid) {
            puts("safe-mode.nds does not match\nthis cart and the supported patch.");
            return false;
        }
        puts("Using verified safe-mode.nds.");
    } else if (errno != ENOENT) {
        puts("Could not open safe-mode.nds.");
        return false;
    }
    printf("Safe-mode sectors %lX and %lX.\n", (unsigned long)sectors[0], (unsigned long)sectors[1]);
    if (!save_backup(root, true, info)) {
        puts("Could not save the block-0 backup.");
        return false;
    }
    if (nrio_confirm_write()) {
        puts("Rewriting and verifying block 0.");
        if (nrio_recovery_install_safe_mode()) { puts("Safe-mode install verified."); return true; }
        else nrio_show_write_error();
    }
    return false;
}

static void install_banner(const char *root, const struct nrio_raw_info *info)
{
    char path[56];
    snprintf(path, sizeof(path), "%s/banner.bin", root);
    FILE *input = fopen(path, "rb");
    if (!input) {
        printf("Put a v1 banner at\n%s\n", path);
        return;
    }
    bool valid = fread(page_data, 1, PAGE, input) == PAGE;
    if (valid) {
        size_t tail = fread(spare_data, 1, SPARE + 1, input);
        valid = !ferror(input) && (tail == 0 || tail == SPARE);
        for (size_t i = 0; valid && i < tail; ++i) valid = spare_data[i] == 0;
    }
    if (fclose(input)) valid = false;
    if (!valid || !nrio_recovery_prepare_sd_banner(page_data)) {
        puts("Banner size, CRC, or target\nspare format check failed.");
        nrio_show_write_error();
        return;
    }
    if (!save_backup(root, true, info)) {
        puts("Could not save the block-0 backup.");
        return;
    }
    puts("Both banner copies will update.");
    if (nrio_confirm_write()) {
        puts("Rewriting and verifying block 0.");
        if (nrio_recovery_install_sd_banner()) puts("Banner install verified.");
        else nrio_show_write_error();
    }
}

static void restore_banner_spare(const char *root, const struct nrio_raw_info *info)
{
    if (!root) { puts("Need SD or Slot-2 for backup."); return; }
    if (!nrio_recovery_prepare_banner_spare_restore()) {
        puts("No verified ARM7 repair.");
        nrio_show_write_error();
        return;
    }
    uint8_t anchors[2][SECTOR];
    if (!save_backup_impl(root, true, info, NULL, anchors)) {
        puts("Could not save the block-0 backup.");
        return;
    }
    printf("Restore ARM7 spare page %u.\nRewrite all of block 0.\nKeep power connected.\n", nrio_arm7_repair_page());
    if (nrio_confirm_write()) {
        uint8_t current[2][SECTOR];
        if (!read_anchors(current) || memcmp(current, anchors, sizeof(current))) {
            puts("Boot anchors changed. No write.");
            return;
        }
        puts("Rewriting and verifying block 0.");
        if (nrio_recovery_install_sd_banner()) puts("ARM7 spare restore verified.");
        else nrio_show_write_error();
    }
}

static void patch_main_marker(const char *root, const struct nrio_raw_info *info)
{
    if (!root) { puts("Need SD or Slot-2 for backup."); return; }
    if (!nrio_recovery_prepare_main_marker()) {
        puts("Main ROM/layout not recognized.\nNo NAND changes made.");
        nrio_show_write_error();
        return;
    }
    if (!nrio_recovery_backup_pages()) {
        puts("Main ROM marker already patched.");
        return;
    }
    uint8_t anchors[2][SECTOR];
    if (!read_anchors(anchors) || !informative_anchors(anchors)) {
        puts("Backup would not be restorable.\nBoot anchors are missing.");
        return;
    }
    if (!save_backup(root, true, info)) {
        puts("Could not verify the backup.");
        return;
    }
    puts("Remove duplicate ARM9 marker.\nKeep the original spare data.");
    if (!nrio_confirm_write()) return;
    uint8_t current[2][SECTOR];
    if (!read_anchors(current) || memcmp(current, anchors, sizeof(current))) {
        puts("Boot anchors changed. No write.");
        return;
    }
    nrio_region_screen("Writing boot block");
    if (nrio_recovery_install_main_marker())
        puts("Block 0 verified.\nRestart to test boot.");
    else nrio_show_write_error();
}

static void restore_saved_block0(const char *root, const struct nrio_raw_info *info)
{
    int index = choose_backup(root, "Restore block 0");
    if (index < 0) return;
    uint32_t bytes;
    uint8_t anchors[2][SECTOR];
    struct backup_info manifest;
    enum backup_result result = load_backup_image(root, index, info, &bytes, anchors, &manifest);
    nrio_region_screen("Review block-0 restore");
    if (result != BACKUP_MANIFEST_INVALID)
        show_restore_identity(info, &manifest, restore_image,
                              result == BACKUP_VALID || result == BACKUP_CART_MISMATCH);
    if (result != BACKUP_VALID) {
        puts(result == BACKUP_CART_MISMATCH ? "ID, geometry or anchors differ." :
                                               "Backup integrity check failed.");
        puts("No NAND changes made.");
        return;
    }
    puts("Image CRCs and anchors match.");
    if (!nrio_recovery_prepare_block0_restore(restore_image, bytes)) {
        puts("Could not stage the restore.");
        nrio_show_write_error();
        return;
    }
    if (!nrio_recovery_backup_pages()) {
        puts("Block 0 already matches backup.");
        return;
    }
    if (!save_backup(root, true, info)) {
        puts("Could not save current block 0.");
        return;
    }
    printf("Restore all of block 0 from\nblock0-%03d.\n", index);
    if (nrio_confirm_write()) {
        uint8_t current[2][SECTOR];
        if (!read_anchors(current) || memcmp(current, anchors, sizeof(current))) {
            puts("Cart data changed after the check.");
            return;
        }
        puts("Rewriting and verifying block 0.");
        if (nrio_recovery_install_block0_restore()) puts("Block-0 restore verified.");
        else nrio_show_write_error();
    }
}

// An absent plane means preserve it. An unreadable plane means stop.
static bool open_force_plane(const char *root, const char *name, FILE **file, long *bytes)
{
    char path[64];
    int length = snprintf(path, sizeof(path), "%s/force-block0/%s", root, name);
    if (length < 0 || (size_t)length >= sizeof(path)) return false;
    *file = fopen(path, "rb");
    if (!*file) return errno == ENOENT;
    return !fseek(*file, 0, SEEK_END) && (*bytes = ftell(*file)) > 0 &&
           !fseek(*file, 0, SEEK_SET);
}

static void force_saved_block0(const char *root, const struct nrio_raw_info *info,
                               const struct nrio_cold_session *session, const struct nrio_cold_report *report)
{
    if (!root) { puts("Need DSi SD or Slot-2 storage."); return; }
    const uint32_t pages = nrio_recovery_pages_per_block();
    if (pages != 64 && pages != 128) { puts("Unsupported erase geometry."); return; }
    FILE *main = NULL, *spare = NULL;
    long main_bytes = 0, spare_bytes = 0;
    uint8_t *records = NULL;
    nrio_region_screen("Force restore boot region");
    if (!open_force_plane(root, "main.bin", &main, &main_bytes) ||
        !open_force_plane(root, "spare.bin", &spare, &spare_bytes)) {
        puts("Could not open/read an image.\nNo NAND changes made.");
        goto done;
    }
    const uint32_t main_pages = main_bytes / PAGE;
    const uint32_t span = nrio_force_restore_pages(pages, main_pages);
    const bool has_spare = spare != NULL;
    if (!main && !spare) {
        puts("Put main.bin and/or spare.bin\nin nrioFiles/force-block0.\nNo NAND changes made.");
        goto done;
    }
    if (!span || (main && (!main_pages || main_bytes % PAGE)) ||
        (spare && spare_bytes != (long)pages * SPARE) || span > info->sectors / (PAGE / SECTOR)) {
        printf("Invalid image size.\nmain.bin: 128, 256 or 512 KiB\n"
               "spare.bin: %lu bytes (block 0)\nNo NAND changes made.\n",
               (unsigned long)pages * SPARE);
        goto done;
    }

    records = malloc(span * (PAGE + SPARE));
    if (!records) {
        puts("Not enough memory to restore.\nNo NAND changes made.");
        goto done;
    }
    bool read_ok = true;
    for (uint32_t i = 0; i < span && read_ok; ++i) {
        uint8_t *out = records + i * (PAGE + SPARE);
        if (i < main_pages) read_ok = fread(out, 1, PAGE, main) == PAGE;
        if (read_ok && has_spare && i < pages)
            read_ok = fread(out + PAGE, 1, SPARE, spare) == SPARE;
    }
    if (main) {
        if (fgetc(main) != EOF || ferror(main)) read_ok = false;
        if (fclose(main)) read_ok = false;
        main = NULL;
    }
    if (spare) {
        if (fgetc(spare) != EOF || ferror(spare)) read_ok = false;
        if (fclose(spare)) read_ok = false;
        spare = NULL;
    }
    if (!read_ok) {
        puts("Could not read complete images.\nNo NAND changes made.");
        goto done;
    }

    show_restore_identity(info, NULL, records, main_pages != 0);
    printf("Replace: %s\n", main_pages && has_spare ? "main + spare" :
           main_pages ? "main only" : "spare only");
    if (main_pages) printf("Main: 000000-%06lX\n", (unsigned long)main_pages * PAGE - 1);
    printf("Spare: %s\nErase blocks: %lu\n", has_spare ? "block 0 only" : "kept",
           (unsigned long)(span / pages));
    if (!has_spare || span > pages || main_pages < span)
        puts("Other data must be readable.");
    puts("Image/cart match NOT checked.\nA wrong image can stop boot.");
    if (!nrio_confirm_write()) goto done;

    // Recheck only the hardware identity, not the contents or boot route.
    struct nrio_raw_info current;
    const bool opened = nrio_slot1_allowed() &&
        (session ? nrio_cold_recovery_open_force(session, &current, report) :
                   select_view(NRIO_RAW_SD_FORCE_BLOCK0, &current));
    if (!opened || current.nand_id != info->nand_id || current.sectors != info->sectors ||
        nrio_recovery_pages_per_block() != pages) {
        puts("Cart changed or no longer reads.\nNo NAND changes made.");
        nrio_cold_report_line(report, "Live NAND recheck failed.");
        goto done;
    }

    nrio_cold_report_line(report, "Restore confirmed. Main pages %lu, spare %u, erase blocks %lu.",
                          (unsigned long)main_pages, (unsigned)has_spare, (unsigned long)(span / pages));
    nrio_region_screen("Writing boot region");
    puts("Erasing, writing and verifying.\nKeep the console powered on.");
    if (nrio_recovery_force_block0(records, span * (PAGE + SPARE), main_pages, has_spare)) {
        puts("\nRestore verified.\nRestart to test boot.");
        nrio_cold_report_line(report, "Restore verified.");
    } else {
        struct nrio_raw_write_error error;
        nrio_recovery_get_write_error(&error);
        if (error.stage == NRIO_RAW_WRITE_READ_BLOCK)
            puts("Could not preserve other data.\nNo NAND changes made.");
        else puts("Restore not verified.");
        if (report) {
            char detail[128];
            nrio_format_write_error(detail, sizeof(detail), &error);
            nrio_cold_report_line(report, "Restore failed (stage %lu).", (unsigned long)error.stage);
            nrio_cold_report_line(report, "Page %lX, detail %lX.", (unsigned long)error.page, (unsigned long)error.detail);
            nrio_cold_report_line(report, "%s", detail);
        } else nrio_show_write_error();
    }
done:
    if (main) fclose(main);
    if (spare) fclose(spare);
    free(records);
}

void nrio_cold_restore_block0(const char *root, const struct nrio_cold_session *session,
                             const struct nrio_cold_report *report)
{
    if (session->pages && nrio_slot1_allowed())
        force_saved_block0(root, &session->info, session, report);
    nrio_recovery_shutdown();
}

static enum nrio_recovery_followup check_cart(const char *root)
{
    enum nrio_recovery_followup next = NRIO_FOLLOWUP_NONE;
    struct nrio_raw_info info;
    uint32_t id;
    enum nrio_report_action action;
    do {
        consoleClear();
        puts("Check Cart\n\nProbing Slot-1 NAND...");
        const bool detected = select_view(NRIO_RAW_MAIN_READ, &info);
        id = detected ? info.nand_id : 0;
        action = nrio_boot_report(root, detected ? &info : NULL, false, &next);
    } while (action == NRIO_REPORT_RETRY);
    if (action == NRIO_REPORT_BACKUP) {
        if (!select_view(NRIO_RAW_MAIN_READ, &info) || info.nand_id != id) {
            puts("Could not reread the same cart.\nPress A to return.");
        } else {
            int index = choose_backup(root, "Check block-0 backup");
            if (index < 0) goto done;
            uint32_t length;
            // Do not reserve this backup scratch space on the stack while
            // Check Cart is building its report.
            static uint8_t anchors[2][SECTOR] __attribute__((aligned(4)));
            static const char *const summary[] = {
                "CRCs and cart anchors match.", "Invalid backup.info.",
                "CRCs pass. Cart anchors differ.", "Bad file size or read failed.",
                "Main CRC mismatch.", "Spare CRC mismatch.", "Both CRCs mismatch.",
            };
            enum backup_result result = load_backup_image(root, index, &info, &length, anchors, NULL);
            consoleClear();
            printf("block0-%03d\n\n%s\n\nPress A to return.\n", index, summary[result]);
        }
        do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
    }
done:
    nrio_recovery_shutdown();
    return action == NRIO_REPORT_NEXT ? next : NRIO_FOLLOWUP_NONE;
}

struct reference_state { const char *root; int index; uint32_t id; bool checked, valid; };

static bool compare_reference(void *context, const struct nrio_raw_info *info, unsigned page,
                              const uint8_t *main, const uint8_t *spare)
{
    struct reference_state *state = context;
    if (!state->checked) {
        uint32_t length;
        uint8_t anchors[2][SECTOR];
        state->checked = true;
        state->id = info->nand_id;
        state->valid = load_backup_image(state->root, state->index, info, &length, anchors, NULL) == BACKUP_VALID;
    }
    if (!state->valid || state->id != info->nand_id || page >= nrio_recovery_pages_per_block()) return false;
    const uint8_t *saved = restore_image + page * (PAGE + SPARE);
    return !memcmp(saved, main, PAGE) && !memcmp(saved + PAGE, spare, SPARE);
}

bool nrioTool_c1_read_test(const char *root)
{
    struct reference_state state = {.root = root, .index = -1};
    consoleClear();
    puts("Compare NAND reads with and\nwithout the last C1 command.\nUse a working N-Card.\n");
    nrio_button_legend_centered("A Choose known-good backup", "X Run without a backup", "B Back");
    unsigned key;
    do { swiWaitForVBlank(); scanKeys(); key = keysDown(); } while (!(key & (KEY_A | KEY_B | KEY_X)));
    if (key & KEY_B) return true;
    if (key & KEY_A) {
        state.index = choose_backup(root, "Known-good backup");
        if (state.index < 0) return true;
    }
    return nrio_c1_diagnostics(root, state.index >= 0 ? compare_reference : NULL, &state);
}

static bool new_capture_directory(const char *root, char directory[40])
{
    for (unsigned i = 0; i < BACKUP_LIMIT; ++i) {
        int len = snprintf(directory, 40, "%s/capture-%03u", root, i);
        if (len < 0 || len >= 40) break;
        if (mkdir(directory, 0777) == 0) return true;
        if (errno != EEXIST) break;
    }
    return false;
}

static bool capture_spare_comparison(const char *directory, struct nrio_rom_spare_compare *comparison,
                                     struct nrio_arm7_plan *plan)
{
    /* Check the manifest/anchors again after the ROM session. This detects
       many swaps but is not a unique hardware identity check. */
    struct nrio_raw_info info;
    uint32_t length;
    uint8_t anchors[2][SECTOR];
    if (!select_view(NRIO_RAW_MAIN_READ, &info) ||
        load_backup_image(directory, 0, &info, &length, anchors, NULL) != BACKUP_VALID)
        return false;
    uint8_t live[SPARE_SIZE];
    static uint8_t early[PAGE] __attribute__((aligned(4)));
    if (!nrio_recovery_read(0, PAGE / SECTOR, early) || memcmp(restore_image, early, PAGE) ||
        !nand_load_page(0, true) || !nand_read_spare(live) ||
        memcmp(restore_image + PAGE, live, SPARE))
        return false;

    char path[56];
    static uint8_t header[NRIO_ROM_HEADER_BYTES];
    snprintf(path, sizeof(path), "%s/cart-rom.nds", directory);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    const bool ok = fread(header, 1, sizeof(header), file) == sizeof(header);
    const uint32_t arm7_offset = ok ? word(header + 0x30) : 0;
    uint8_t arm7[SPARE];
    const bool arm7_read = ok && arm7_offset >= NRIO_ROM_HEADER_BYTES && arm7_offset <= LONG_MAX &&
                          word(header + 0x3c) == sizeof(arm7) &&
                          !fseek(file, arm7_offset, SEEK_SET) &&
                          fread(arm7, 1, sizeof(arm7), file) == sizeof(arm7);
    if (fclose(file) || !ok) return false;
    *plan = (struct nrio_arm7_plan){.result = NRIO_ARM7_PREVIEW_INCOMPLETE};
    if (arm7_read) {
        const unsigned pages[] = {1, 4, 5};
        uint8_t copies[3][SPARE], retry[SPARE];
        unsigned stable = 0;
        for (unsigned i = 0; i < sizeof(pages) / sizeof(pages[0]); ++i) {
            const unsigned pg = pages[i];
            if (nand_load_page(pg, true) && nand_read_spare(copies[i]) &&
                nand_load_page(pg, true) && nand_read_spare(retry) &&
                !memcmp(copies[i], retry, SPARE) &&
                !memcmp(copies[i], restore_image + pg * (PAGE + SPARE) + PAGE, SPARE))
                stable |= 1u << i;
        }
        nrio_preview_arm7(arm7, copies[0], stable,
                          !memcmp(header, early + 0x400, SECTOR), plan);
    }
    *comparison = nrio_compare_cart_spare(header, live, early);
    return true;
}

static bool capture_read_sector(void *context, uint32_t lba, uint8_t *data)
{
    (void)context;
    return nrio_recovery_read(lba, 1, data);
}

static unsigned save_fireline_capture(const char *directory,
                                      const struct nrio_fireline_layout *layout)
{
    static const char *const names[] = {
        "OS-MAP.BIN", "DIR-MAP.BIN", "OS-HEAD.BIN", "DIR-HEAD.BIN",
    };
    unsigned saved = 0;
    for (unsigned i = 0; i < NRIO_FIRELINE_CAPTURE_SECTORS; ++i) {
        if (!(layout->present & (1u << i))) continue;
        char path[64], temporary[72];
        snprintf(path, sizeof(path), "%s/%s", directory, names[i]);
        snprintf(temporary, sizeof(temporary), "%s.part", path);
        FILE *file = fopen(temporary, "wb");
        if (!file) continue;
        bool ok = fwrite(layout->sectors[i], 1, SECTOR, file) == SECTOR;
        if (fclose(file)) ok = false;
        if (ok && rename(temporary, path) == 0) saved |= 1u << i;
        else remove(temporary);
    }
    return saved;
}

static bool copy_support_log(const char *root, const char *directory, uint32_t nand_id)
{
    // Search only conversion/region sessions for the current NAND type.
    char source[72], selected[72] = {0};
    time_t newest = 0;
    DIR *folders = opendir(root);
    if (!folders) return false;
    struct dirent *entry;
    while ((entry = readdir(folders))) {
        if (strlen(entry->d_name) != 10 || strncmp(entry->d_name, "region-", 7)) continue;
        snprintf(source, sizeof(source), "%s/%.10s/SESSION.TXT", root, entry->d_name);
        struct stat st;
        if (stat(source, &st) || !S_ISREG(st.st_mode) || st.st_mtime < newest ||
            (st.st_mtime == newest && strcmp(source, selected) < 0)) continue;
        FILE *file = fopen(source, "rb");
        if (!file) continue;
        char header[96];
        unsigned long id;
        bool same = fgets(header, sizeof(header), file) && fgets(header, sizeof(header), file) &&
                    sscanf(header, "NAND ID %lx", &id) == 1 && id == nand_id;
        fclose(file);
        if (same) {
            newest = st.st_mtime;
            strcpy(selected, source);
        }
    }
    closedir(folders);
    if (!*selected) return false;
    FILE *in = fopen(selected, "rb");
    if (!in) return false;
    char output[64];
    snprintf(output, sizeof(output), "%s/SESSION.TXT", directory);
    FILE *out = fopen(output, "wb");
    bool ok = out != NULL;
    size_t bytes;
    char chunk[256];
    while (ok && (bytes = fread(chunk, 1, sizeof(chunk), in)) != 0)
        ok = fwrite(chunk, 1, bytes, out) == bytes;
    if (ferror(in)) ok = false;
    fclose(in);
    if (out && fclose(out)) ok = false;
    if (!ok) remove(output);
    return ok;
}

void nrioTool_export_support(const char *root)
{
    nrio_region_screen("Export support reports");
    char directory[40];
    if (!root || !new_capture_directory(root, directory)) {
        puts("Could not create report folder.");
    } else {
        struct nrio_raw_info info;
        const bool detected = select_view(NRIO_RAW_MAIN_READ, &info);
        const bool report = nrio_boot_report(directory, detected ? &info : NULL, true, NULL)
                            != NRIO_REPORT_SAVE_FAILED;
        nrio_recovery_shutdown();
        const bool session = detected && copy_support_log(root, directory, info.nand_id);
        char path[64];
        snprintf(path, sizeof(path), "%s/BUILD.TXT", directory);
        FILE *build = fopen(path, "w");
        bool saved = build && fprintf(build, "nrioTool support export\n"
                                      "ARM9 support module: %s %s\n"
                                      "NAND ID: %08lX\n", __DATE__, __TIME__,
                                      (unsigned long)(detected ? info.nand_id : 0)) >= 0;
        if (build && fclose(build)) saved = false;
        nrio_region_screen("Support reports");
        printf("%s\nCheck Cart: %s\nLatest matching session: %s\nBuild info: %s\nNo raw dump or ROM included.\n",
               directory, report ? "saved" : "failed", session ? "saved" : "not saved",
               saved ? "saved" : "failed");
    }
    puts("\nA or B Back");
    do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
}

void nrioTool_export_recovery(const char *root)
{
    char directory[40], path[64];
    consoleClear();
    puts("Export recovery bundle\n\nReads the cart only.\nSaves to separate storage.\n\nA Continue  B Cancel");
    do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
    if (keysDown() & KEY_B) return;
    if (!new_capture_directory(root, directory)) {
        puts("Could not create capture folder.");
        goto done;
    }
    struct nrio_raw_info info;
    const bool detected = select_view(NRIO_RAW_MAIN_READ, &info);
    const bool saved_block = detected && save_backup(directory, false, &info);
    const bool still_detected = select_view(NRIO_RAW_MAIN_READ, &info);
    /* Export owns this buffer until its final screen. Check Cart uses a
       separate buffer so it cannot overwrite the capture log fields. */
    static struct nrio_fireline_layout fireline;
    memset(&fireline, 0, sizeof(fireline));
    if (still_detected)
        nrio_fireline_inspect(capture_read_sector, NULL, info.sectors, &fireline);
    const unsigned saved_maps = save_fireline_capture(directory, &fireline);
    const bool saved_report = nrio_boot_report(directory, still_detected ? &info : NULL, true, NULL)
                              != NRIO_REPORT_SAVE_FAILED;
    nrio_recovery_shutdown();
    consoleClear();
    printf("Saved to %s\n\n", strrchr(directory, '/') + 1);
    printf("Block 0: %s\nCheck Cart: %s\n\n", saved_block ? "saved" : "not saved",
           saved_report ? "saved" : "not saved");
    puts("A Add ROM dump  B Skip");
    do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
    struct nrio_rom_dump rom;
    const bool tried_rom = !(keysDown() & KEY_B);
    const bool saved_rom = tried_rom && nrio_dump_cart_rom(directory, false, &rom);
    struct nrio_rom_spare_compare comparison;
    struct nrio_arm7_plan arm7;
    const bool compared = saved_block && saved_rom &&
                          capture_spare_comparison(directory, &comparison, &arm7);
    nrio_recovery_shutdown();

    snprintf(path, sizeof(path), "%s/CAPTURE.TXT", directory);
    FILE *log = fopen(path, "w");
    bool saved_log = false;
    if (log) {
        fprintf(log, "N-Card recovery capture (read-only)\nBlock 0: %s\nCheck Cart: %s\nROM: %s\n",
                saved_block ? "saved" : "not saved", saved_report ? "saved" : "not saved",
                saved_rom ? "saved" : tried_rom ? "stopped or cancelled" : "skipped");
        fprintf(log, "Legacy maps/headers captured (mask): %X.\n"
                     "OS pointer %08lX (%s). Directory pointer %08lX (%s).\n",
                saved_maps, (unsigned long)fireline.os_address, fireline.known_os ? "match" : "unconfirmed",
                (unsigned long)fireline.dir_address, fireline.known_dir ? "match" : "unconfirmed");
        if (saved_rom) {
            fprintf(log, "ROM bytes: %lu (%s)\nROM CRC32: %08lX\nROM chip ID: %08lX\n",
                    (unsigned long)rom.bytes, rom.uses_declared_size ? "used size" : "header capacity",
                    (unsigned long)rom.crc, (unsigned long)rom.chip_id);
            fprintf(log, "Secure-area CRC16: header %04X, decoded dump %04X (may differ).\n",
                    (unsigned)rom.header_secure_crc, (unsigned)rom.dump_secure_crc);
            fputs("ROM 0x1000-0x3FFF is zero-filled; secure area is in dumper form.\n", log);
            if (rom.early_b7_spare_matches < 0)
                fputs("Early B7 0x400 comparison: read failed.\n", log);
            else {
                fprintf(log, "Early B7 0x400 vs. header read: %d of 64 bytes match.\n",
                        rom.early_b7_spare_matches);
                if (rom.early_b7_main_matches >= 0)
                    fprintf(log, "Early B7 0xC00-0xFFF vs. header read: %d of 1024 bytes match.\n",
                            rom.early_b7_main_matches);
                else fputs("Early B7 0xC00 comparison: read failed.\n", log);
            }

            if (!compared)
                fputs("ROM/spare comparison not verified against the original raw capture.\n", log);
            else {
                fprintf(log, "ROM 0x400-0x43F vs. spare page 0: %u of 64 bytes match (spare %s).\n",
                        comparison.matches, comparison.spare_erased ? "all FF" : "populated");
                fprintf(log, "Consecutive repeats of the ROM record at 0x80-byte intervals: %u.\n",
                        comparison.following_repeats);
                fprintf(log, "ROM 0x800-0xBFF masked spare copies: %u of 8.\n", comparison.masked_copies);
                if (arm7.handoff)
                    fprintf(log, "ROM ARM7 %08lX matches spare: page 1 %s, page 4 %s, page 5 %s.\n",
                            (unsigned long)arm7.handoff, arm7.match_mask & 1 ? "yes" : "no",
                            arm7.match_mask & 2 ? "yes" : "no", arm7.match_mask & 4 ? "yes" : "no");
                if (arm7.result == NRIO_ARM7_PREVIEW_CANDIDATE)
                    fprintf(log, "ARM7 preview: page %u is a repair candidate. No write staged.\n", arm7.page);
                else if (arm7.result == NRIO_ARM7_PREVIEW_INTACT)
                    fputs("ARM7 preview: all three copies intact.\n", log);
                else if (arm7.result == NRIO_ARM7_PREVIEW_CONFLICT)
                    fputs("ARM7 preview: copies disagree; no candidate.\n", log);
                else fputs("ARM7 preview unavailable: header, variant or reads not verified.\n", log);
                fprintf(log, "ROM 0xC00-0xFFF vs. main NAND 0x000-0x3FF: %u of 1024 bytes match.\n",
                        comparison.main_matches);
            }
        }
        const bool ok = !ferror(log);
        saved_log = fclose(log) == 0 && ok;
    }
    consoleClear();
    printf("Capture %s\n\n", strrchr(directory, '/') + 1);
    printf("Block 0: %s\nCheck Cart: %s\nROM: %s\n", saved_block ? "saved" : "not saved",
           saved_report ? "saved" : "not saved", saved_rom ? "saved" : tried_rom ? "not saved" : "skipped");
    if (saved_maps) puts("Legacy map sectors saved.");
    if (!saved_log) puts("Could not save CAPTURE.TXT.");
    if (compared) printf("ROM/spare match: %u/64 bytes.\n", comparison.matches);
    if (compared && arm7.result == NRIO_ARM7_PREVIEW_CANDIDATE)
        printf("ARM7 candidate: page %u.\n", arm7.page);
done:
    puts("\nA or B Back");
    do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
}

static enum nrio_recovery_followup recovery_action(int action, const char *root, bool guided,
                                                    struct nrio_disk_review *manual)
{
    struct nrio_raw_info info;
    // Retired XuluMenu firmware actions must never fall through to safe mode.
    const bool disk = action == NRIO_DISK_REVIEW || action == NRIO_DISK_INSTALL || action == NRIO_DISK_LINKER;
    if (!disk && (action < 0 || action > 17 || action == 10)) return NRIO_FOLLOWUP_NONE;
    disk_result = false;
    const bool show_log = disk || action == 7 || action == 8 || action == 11;
    if (show_log) {
        TopDebugOverlayBegin();
        disk_panel_active = true;
        nrio_disk_panel(disk ? "XuluDisk Manager" : "uDisk setup",
                        action == NRIO_DISK_REVIEW ? "Read-only review\nChecking the N-Card..." :
                        "Checking the N-Card...\nReview required before writing.", false);
    }
    consoleClear();
    if (action == 5) return check_cart(root);
    enum nrio_recovery_followup next = NRIO_FOLLOWUP_NONE;
    if (action == NRIO_DISK_LINKER || (manual && manual->missing)) {
        struct nrio_fat_check check = {0};
        if (nrioTool_check_report_filesystem(&check) != NRIO_CART_FS_NO_MAP ||
            check.markers || check.rejected || check.read_errors) {
            nrio_disk_panel("Save check stopped", "Cannot verify missing map.\nNo changes made.", true);
            goto finish_action;
        }
    }
    enum nrio_raw_mode mode = (action == 1 || action == 3)
        ? NRIO_RAW_SD_BANNER_INSTALL : NRIO_RAW_SAFE_MODE_INSTALL;
    if (action == 2) mode = NRIO_RAW_MAIN_READ;
    if (action == 4 || action == 12) mode = NRIO_RAW_SD_BLOCK0_RESTORE;
    if (action == 13) mode = NRIO_RAW_SD_FORCE_BLOCK0;
    if (disk || (action >= 6 && action <= 11) || (action >= 14 && action <= 18)) mode = NRIO_RAW_SD_REGION_INSTALL;
    if (!select_view(mode, &info)) {
        uint32_t id;
        enum nrio_cart_probe_state probe = nrio_cart_probe_result(&id);
        if (probe == NRIO_CART_PROBE_FOREIGN)
            puts("This is not an N-Card.\nNo changes made.");
        else if (probe == NRIO_CART_PROBE_ID_CHANGED)
            puts("NAND ID or geometry unstable.\nNo changes made.\nSee Check Cart.");
        else {
            printf("Could not probe Slot-1 NAND.\nLast ID: %08lX\nNo changes made.\n", (unsigned long)id);
            if (action == 13) puts("See Check Cart for probe steps.");
        }
    } else if (action == 2) {
        if (!save_backup(root, false, &info)) puts("Could not save the block-0 backup.");
    } else if (!nrio_recovery_bind_workspace(workspace, sizeof(workspace))) {
        puts("Could not reserve the erase buffer.");
    } else if (action == 13) {
        force_saved_block0(root, &info, NULL, NULL);
    } else if (action == 14) {
        if (nrio_convert_direct_boot(root, &info, restore_image, false)) next = NRIO_FOLLOWUP_FINALIZE;
    } else if (action == 16) {
        if (nrio_convert_direct_boot(root, &info, restore_image, true) && guided)
            next = NRIO_FOLLOWUP_REVIEWED;
    } else if (action == 17) {
        int index = choose_capture(root, "Restore saved conversion", true);
        if (index >= 0) nrio_restore_conversion(root, (unsigned)index, &info, restore_image);
    } else if (action == 15) {
        repair_boot_padding(root, &info);
    } else if (action == 12) {
        patch_main_marker(root, &info);
    } else if (manual) {
        const bool preview=action==NRIO_DISK_REVIEW;
        if (nrio_reviewed_xuludisk(root,&info,restore_image,manual,preview,manual->missing))
            next=preview ? NRIO_FOLLOWUP_REVIEWED : NRIO_FOLLOWUP_VERIFIED;
    } else if (action == NRIO_DISK_LINKER) {
        if (nrio_install_unmapped_linker(root, &info, restore_image) && guided) next=NRIO_FOLLOWUP_VERIFIED;
    } else if (disk) {
        if (nrio_manage_xuludisk(root, &info, restore_image, action == NRIO_DISK_REVIEW) && guided)
            next=action==NRIO_DISK_REVIEW ? NRIO_FOLLOWUP_REVIEWED : NRIO_FOLLOWUP_VERIFIED;
    } else if (action == 11) {
        nrio_install_custom_udisk(root, &info, restore_image);
    } else if (action == 9) {
        nrio_bypass_safe_mode(root, &info, restore_image, save_snapshot_block0);
    } else if (action >= 6 && action <= 8) {
        safe_panels_enabled = action == 6;
        if (nrio_install_region(root, &info, restore_image, action >= 7, action == 8) && guided)
            next=NRIO_FOLLOWUP_VERIFIED;
        safe_panels_enabled = false;
    } else if (action == 4) {
        restore_saved_block0(root, &info);
    } else if (action == 3) {
        restore_banner_spare(root, &info);
    } else if (action == 1) {
        install_banner(root, &info);
    } else {
        if (install_safe_mode(root, &info) && guided) next=NRIO_FOLLOWUP_VERIFIED;
    }
finish_action:
    nrio_recovery_shutdown();
    if (disk_panel_active) {
        OperationPage(false, disk_title, disk_result ? disk_body : "See the result on the top screen.\nKeep your backups.",
                      guided && next!=NRIO_FOLLOWUP_NONE ? "A   Continue    B   Exit" : "A / B   Back", NULL);
    } else if (next == NRIO_FOLLOWUP_REVIEWED) {
        puts("\nA Review install  B Exit");
    } else puts(next == NRIO_FOLLOWUP_NONE ? "\nA or B Back" : "\nA Setup options  B Back");
    for (;;) {
        swiWaitForVBlank();
        if (nrio_slot1_changed()) {
            next = NRIO_FOLLOWUP_NONE;
            break;
        }
        scanKeys();
        if (keysDown() & KEY_B) {
            next = NRIO_FOLLOWUP_NONE;
            break;
        }
        if (keysDown() & KEY_A) break;
    }
    if (disk_panel_active) {
        disk_panel_active = false;
        WorkspaceEnd();
        TopDebugOverlayEnd();
    }
    return next;
}

enum nrio_recovery_followup nrioTool_sd_recovery(int action, const char *root)
{
    return recovery_action(action,root,false,NULL);
}

enum nrio_recovery_followup nrio_guided_recovery(int action, const char *root)
{
    if (action!=0 && action!=8 && action!=16 && action!=NRIO_DISK_REVIEW && action!=NRIO_DISK_LINKER)
        return NRIO_FOLLOWUP_NONE;
    return recovery_action(action,root,true,NULL);
}

enum nrio_recovery_followup nrio_manual_disk(const char *root, struct nrio_disk_review *review,
                                            bool preview, bool missing)
{
    if (!review || !root) return NRIO_FOLLOWUP_NONE;
    if (preview) *review=(struct nrio_disk_review){.missing=missing};
    if (review->missing!=missing || (!preview && !review->valid)) return NRIO_FOLLOWUP_NONE;
    enum nrio_recovery_followup result=recovery_action(
        preview ? NRIO_DISK_REVIEW : NRIO_DISK_INSTALL,root,true,review);
    if (result!=NRIO_FOLLOWUP_REVIEWED) review->valid=false;
    return result;
}
