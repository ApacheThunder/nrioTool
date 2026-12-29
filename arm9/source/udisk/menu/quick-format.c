#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "recovery_nand/raw_nand.h"
#include "recovery/region-recovery.h"
#include "dump-cart/srl-dump.h"
#include "udisk-setup.h"
#include "cart/cart-dldi.h"
#include "format-check.h"
#include "udisk-upgrade-check.h"
#include "udisk/format-native.h"
#include "udisk/runtime.h"
#include "ui/ui.h"

static const char *const stages[] = {
    [UDISK_FORMAT_CHECK] = "Preflight",
    [UDISK_FORMAT_BITMAP] = "Reading bad-block bitmap",
    [UDISK_FORMAT_ERASE] = "Erasing filesystem blocks",
    [UDISK_FORMAT_FAT] = "Writing FAT and root directory",
    [UDISK_FORMAT_MAP] = "Publishing NAND map",
    [UDISK_FORMAT_COMPLETE] = "Format complete",
    [UDISK_FORMAT_TEST] = "Testing NAND data blocks",
    [UDISK_FORMAT_SAVE_BITMAP] = "Saving bad-block bitmap",
};

static bool check_sector(void *unused, uint32_t lba, uint8_t sector[512])
{
    (void)unused;
    return nrio_recovery_read(lba, 1, sector);
}

static bool read_page(void *unused, uint32_t row, uint8_t record[UDISK_NATIVE_RECORD])
{
    (void)unused;
    if (!nand_load_page(row, false)) return false;
    for (unsigned i = 0; i < SECTORS_PER_PAGE; ++i)
        if (!nand_read_sector(i, record + i * SECTOR_SIZE)) return false;
    return nand_load_page(row, true) && nand_read_spare(record + PAGE_SIZE);
}

static bool erase_block(void *unused, uint32_t row)
{
    (void)unused;
    return nand_erase_block(row);
}

static bool program_page(void *unused, uint32_t row, const uint8_t record[UDISK_NATIVE_RECORD])
{
    (void)unused;
    return nand_program_page(row, record);
}

static void format_progress(void *context, enum udisk_native_format_stage stage,
                            uint32_t done, uint32_t total)
{
    FILE *log = context;
    char count[31];
    if (total) snprintf(count, sizeof(count), "%s %lu/%lu",
                        stage == UDISK_FORMAT_TEST ? "Testing" : "Erasing",
                        (unsigned long)done, (unsigned long)total);
    else snprintf(count, sizeof(count), "%.30s", stages[stage]);
    MenuProgressQueue(88, count);
    if (log) {
        fprintf(log, "%s %lu/%lu\n", stages[stage], (unsigned long)done, (unsigned long)total);
        fflush(log);
    }
}

struct format_plan {
    uint32_t pages, route[2];
    enum nrio_boot_kind kind[2];
};

static bool direct_boot(enum nrio_boot_kind kind)
{
    return kind == NRIO_BOOT_UDISK || kind == NRIO_BOOT_XULU || kind == NRIO_BOOT_COMPACT;
}

static bool format_plan(const struct nrio_raw_info *info,
                        struct format_plan *plan)
{
    *plan = (struct format_plan){.pages = nrio_recovery_pages_per_block()};
    if (plan->pages != 64 && plan->pages != 128) {
        puts("Unsupported erase geometry.");
        return false;
    }

    const uint32_t data_base = plan->pages == 128 ? 0x1000000 : 0x800000;
    struct udisk_ftl_metadata meta;
    if (!udisk_ftl_metadata_ranges(data_base, plan->pages * PAGE_SIZE, &meta)) return false;

    const uint32_t tables[] = {NRIO_RAW_PRIMARY_TABLE, NRIO_RAW_SECONDARY_TABLE};
    uint8_t header[SECTOR_SIZE];
    if (!nrio_recovery_read(2, 1, header) || memcmp(header, "DSGB", 4) ||
        memcmp(header + 0xc, "DSGB", 4)) {
        puts("No recognized N-Card header.");
        return false;
    }

    bool safe_mode = false;
    for (unsigned i = 0; i < 2; ++i) {
        struct nrio_boot_rom rom = nrio_inspect_boot(tables[i], info->sectors);
        plan->kind[i] = rom.kind;
        bool safe = rom.kind == NRIO_BOOT_STOCK || rom.kind == NRIO_BOOT_PATCHED;
        if (!i) safe_mode = safe;
        if (i && !safe_mode && (rom.kind == NRIO_BOOT_ERASED || rom.kind == NRIO_BOOT_SKIPPED))
            continue;
        if (i && !direct_boot(rom.kind)) {
            enum nrio_udisk_layout stock = nrio_udisk_classify(check_sector, NULL, info->sectors);
            if (stock == NRIO_UDISK_LAYOUT_LEGACY_123) {
                /* The legacy wrapper has a separately fingerprinted map. */
                rom.address = 0x80000;
                rom.size = 0xc0000;
            } else if (stock == NRIO_UDISK_LAYOUT_STOCK_145 && rom.address) {
                rom.size = 0xc0000;
            } else {
                printf("Secondary firmware unverified.\n%s\n", nrio_boot_kind_name(rom.kind));
                return false;
            }
        } else if (!i && !safe && !direct_boot(rom.kind)) {
            printf("Primary firmware unverified.\n%s\n", nrio_boot_kind_name(rom.kind));
            return false;
        }
        if (rom.kind == NRIO_BOOT_UDISK) rom.size = 0xc0000;
        if (!nrio_srl_format_check(tables[i], rom.address, rom.size, meta.bad_block_begin,
                                   &plan->route[i])) {
            printf("%s boot map unsafe\nor unreadable.\n", i ? "Secondary" : "Primary");
            return false;
        }
        if (!i && rom.kind == NRIO_BOOT_XULU &&
            rom.address == NRIO_RAW_SECONDARY_TABLE) {
            /* On this direct-boot layout 0x40000 is the verified XuluMenu
             * header, not a separate map. All chunks in use were checked
             * against the first format write above. */
            plan->kind[1] = NRIO_BOOT_SKIPPED;
            break;
        }
    }

    return true;
}

// Drop raw access and rebuild the translation map just as the next
// application would. Never retry a destructive operation on a mismatch.
static bool verify_format(bool aligned32, uint32_t sectors, FILE *log)
{
    static uint8_t boot[512] __attribute__((aligned(4)));
    nrio_recovery_shutdown();
    const DISC_INTERFACE *io = nrioTool_open_cart_sectors(false);
    bool read = io && io->readSectors(0, 1, boot);
    if (io) nrioTool_close_cart_sectors();
    unsigned actual = read ? nrio_cluster_kib(boot) : 0;
    bool ok = read && nrio_format_matches(boot, sectors, aligned32);
    if (log) fprintf(log, "FAT readback %s, requested %u KiB, observed %u KiB (0 = unavailable)\n",
                     ok ? "verified" : "failed", aligned32 ? 32u : 64u, actual);
    if (!ok) {
        puts("Format wrote data.");
        puts(!read ? "Cannot reread FAT boot sector." : "FAT boot sector mismatch.");
        printf("Requested %u KiB clusters.\n", aligned32 ? 32u : 64u);
        if (actual) printf("Cart reports %u KiB.\n", actual);
        puts("Run Check Cart before setup.\nDo not format again.");
    } else {
        printf("Verified %u KiB clusters.\n", actual);
    }
    return ok;
}

static bool run_format(const char *root, bool full, bool aligned32)
{
    struct nrio_raw_info info;
    bool ok = false;
    consoleClear();
    puts("Checking N-Card for format...");
    if (!nrio_srl_open(&info)) {
        puts("Could not probe Slot-1 NAND.");
        goto done;
    }
    struct format_plan plan;
    if (!format_plan(&info, &plan)) {
        puts("No changes made.");
        goto done;
    }

    consoleClear();
    const char *title = aligned32 ? "Quick Format 32 KiB" : full ? "Full Format 64 KiB" : "Quick Format 64 KiB";
    puts(title);
    puts("\nThis erases all cart files.\n"
         "Back up anything you need.\n"
         "Boot firmware is not updated.");
    puts("Can create a missing filesystem.");
    if (full) puts("\nTests every usable block.\nThis can take a long time.\nKeep the console powered.");
    if (aligned32) puts("\nFAT12/16 picked by capacity.\nStock uDisk boot untested.");
    puts("\nL+R+A Format   B Back");
    if (!nrio_udisk_confirm(title,
                            "!Erase all N-Card files?\nBack up important files first.\n"
                            "Boot firmware is kept.\nKeep power connected.\nHold L and R, then press A.",
                            "L + R + A   Format")) {
        nrio_recovery_shutdown();
        return false;
    }
    /* Re-probe after confirmation to catch a removed or changed cart. */
    struct nrio_raw_info after;
    struct format_plan second;
    if (!nrio_srl_open(&after) || after.nand_id != info.nand_id || after.sectors != info.sectors ||
        !format_plan(&after, &second) || second.pages != plan.pages ||
        second.route[0] != plan.route[0] || second.route[1] != plan.route[1] ||
        second.kind[0] != plan.kind[0] || second.kind[1] != plan.kind[1]) {
        puts("Cart changed or read failed.\nNo changes made.");
        goto done;
    }
    FILE *log = NULL;
    if (root) {
        char path[64];
        mkdir(root, 0777);
        snprintf(path, sizeof(path), "%s/UDISK-FORMAT.TXT", root);
        log = fopen(path, "a");
    }
    if (log) fprintf(log, "\nNative %s Format. NAND %08lX\n", aligned32 ? "experimental 32 KiB aligned" : full ? "Full" : "Quick",
                     (unsigned long)info.nand_id);
    const struct udisk_native_format_io io = {log, read_page, erase_block, program_page, format_progress};
    struct udisk_native_format_report result;
    uint32_t data_lba = 0;
    consoleClear();
    WorkspaceAt(8, 40);
    puts(title);
    WorkspaceAt(8, 136);
    puts("Do not turn off the console.");
    ok = aligned32 ? udisk_native_aligned_32k_format(&io, info.sectors, plan.pages, &result, &data_lba)
              : full ? udisk_native_full_format(&io, info.sectors, plan.pages, &result)
                   : udisk_native_quick_format(&io, info.sectors, plan.pages, &result);
    MenuProgressCancel();
    consoleClear();
    const unsigned fat_bits = aligned32 && ok ? udisk_aligned_32k_fat_bits(result.sectors, data_lba) : 0;
    bool written = ok;
    if (written) ok = verify_format(aligned32, result.sectors, log);
    if (ok) {
        printf("FAT sectors %lu\nSkipped blocks %lu\n", (unsigned long)result.sectors,
               (unsigned long)result.bad_blocks);
        if (full) printf("Tested blocks %lu\nNew failures %lu\n",
            (unsigned long)result.tested_blocks,
            (unsigned long)(result.bad_blocks - result.known_bad_blocks));
        if (aligned32) printf("FAT%u, data LBA %lX\n", fat_bits, (unsigned long)data_lba);
        puts("Install the menu files next.");
    } else if (!written) {
        consoleClear();
        printf("Format stopped.\n%s\nPage %08lX\n", stages[result.stage], (unsigned long)result.page);
        if (result.stage == UDISK_FORMAT_CHECK) {
            if (result.page) {
                const uint32_t base = plan.pages == 128 ? 0x1000000 : 0x800000;
                puts(result.page * PAGE_SIZE >= base - 0x100000 ?
                     "No verified FAT map space." : "Bad-block area not verified.");
                puts("Run Check Cart. Keep backups.");
            }
            puts("No NAND changes made.");
        }
    }
    if (log) {
        fprintf(log, "Stage %u, page %08lX, map %08lX, %lu skipped blocks\n", (unsigned)result.stage,
                (unsigned long)result.page, (unsigned long)result.map_address, (unsigned long)result.bad_blocks);
        if (aligned32 && ok) fprintf(log, "FAT%u, 64 sectors/cluster, data LBA %08lX\n",
                                    fat_bits, (unsigned long)data_lba);
        if (full) fprintf(log, "Tested %lu, previously marked %lu, bitmap %08lX\n",
                          (unsigned long)result.tested_blocks, (unsigned long)result.known_bad_blocks,
                          (unsigned long)result.bitmap_address);
        fclose(log);
    }
    if (written) {
        nrio_udisk_wait_back();
        return ok;
    }
done:
    nrio_recovery_shutdown();
    nrio_udisk_wait_back();
    return ok;
}


bool nrioTool_quick_format(const char *root) { return run_format(root, false, false); }
bool nrioTool_full_format(const char *root) { return run_format(root, true, false); }
bool nrioTool_test_32k_format(const char *root) { return run_format(root, false, true); }

#include <errno.h>
#include <stdlib.h>
#include "cart/slot1-watch.h"
#include "game-maps.inc"
