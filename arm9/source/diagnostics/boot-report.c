#include "recovery/archive-safe-mode.h"
#include <nds.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include "boot-report.h"
#include "fat-screen.h"
#include "check-cart-next.h"
#include "cart/slot1-watch.h"
#include "fireline-layout.h"
#include "recovery/boot-spare.h"
#include "boot-identity.h"
#include "dump-cart/srl-dump.h"
#include "cart/cart-probe.h"
#include "cart/nrio_card.h"
#include "common/assets/bundle-assets.h"
#include "ui/button-legend.h"
#include "ui/check-cart-view.h"
#include "nand-health.h"
#include "nand-capacity-probe.h"
#include "recovery_nand/raw_nand.h"
#include "recovery/region-recovery.h"
#include "udisk/menu/udisk-setup.h"
#include "udisk/menu/udisk-setup-io.h"
#include "udisk/menu/udisk-upgrade-check.h"
#include "udisk/menu/xulu-install.h"

enum { PAGE_COUNT = 7, REPORT_LINES = 20, LINE_BYTES = 64, SECTOR = 512 };
struct report_page { char line[REPORT_LINES][LINE_BYTES]; unsigned count; };
enum menu_file { NOT_CHECKED, MISSING, VALID_HEADER, UNKNOWN_HEADER, READ_ERROR };
enum early_state { NO_READ, UNSTABLE_MAIN, ERASED, KNOWN_HEADER, UNKNOWN_MAIN };
enum fat_state { PROBE_LOST, MISSING_MAP, MOUNT_FAILED, MOUNTED };

static const char *fat_failure(enum fat_state state, const struct nrio_fat_check *check)
{
    if (state == PROBE_LOST) return "NAND probe failed on recheck.";
    if (state == MOUNT_FAILED) return "Map found. FAT mount failed.";
    if (check->read_errors) return "Could not read all map records.";
    if (check->rejected) return "FAT map records failed checks.";
    return "No FAT map markers found.";
}

static void line(struct report_page *p, const char *fmt, ...)
{
    if (p->count >= REPORT_LINES) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(p->line[p->count++], LINE_BYTES, fmt, args);
    va_end(args);
}

static bool rom_probe_known;
static uint32_t last_rom_status;

void nrio_forget_rom_probe(void)
{
    rom_probe_known = false;
    last_rom_status = 0;
}

void nrio_note_rom_probe(uint32_t status)
{
    rom_probe_known = true;
    last_rom_status = status;
}

static void add_last_rom_probe(struct report_page *page)
{
    if (!rom_probe_known) line(page, "Last ROM init: not attempted");
    else if (last_rom_status) line(page, "Last ROM init failed (%02lX)", (unsigned long)last_rom_status);
    else line(page, "Last ROM init: OK");
}

static bool blank_ff(const uint8_t *p, size_t count)
{
    for (size_t i = 0; i < count; ++i) if (p[i] != 0xff) return false;
    return true;
}

static enum early_state check_early(unsigned pages, uint32_t *card_type,
                                    struct nrio_gao_identity *gao, bool *has_gao)
{
    // Check Cart runs synchronously on ARM9. Keep full NAND pages off the
    // stack, which shares DTCM with the linked driver workspace.
    static uint8_t main[PAGE_SIZE] __attribute__((aligned(4)));
    static uint8_t retry[PAGE_SIZE] __attribute__((aligned(4)));
    static uint8_t spare[SPARE_SIZE] __attribute__((aligned(4)));
    if (!nrio_recovery_read(0, PAGE_SIZE / SECTOR, main) ||
        !nrio_recovery_read(0, PAGE_SIZE / SECTOR, retry)) return NO_READ;
    if (memcmp(main, retry, sizeof(main))) return UNSTABLE_MAIN;
    *has_gao = nrio_gao_identity(main, gao);
    if (!memcmp(main + 0x400, "DSGB", 4) && !memcmp(main + 0x40c, "DSGB", 4)) {
        *card_type = main[0x408] | (uint32_t)main[0x409] << 8 |
                     (uint32_t)main[0x40a] << 16 | (uint32_t)main[0x40b] << 24;
        return KNOWN_HEADER;
    }
    if (!blank_ff(main, sizeof(main))) return UNKNOWN_MAIN;
    if (pages != 64 && pages != 128) return UNKNOWN_MAIN;
    for (unsigned i = 0; i < pages; ++i) {
        if (i && !nrio_recovery_read(i * (PAGE_SIZE / SECTOR), PAGE_SIZE / SECTOR, main)) return NO_READ;
        if (!blank_ff(main, sizeof(main))) return UNKNOWN_MAIN;
        if (!nand_load_page(i, true) || !nand_read_spare(spare)) return NO_READ;
        if (!blank_ff(spare, sizeof(spare))) return UNKNOWN_MAIN;
    }
    return ERASED;
}

static bool read_spare_record(void *unused, unsigned page, uint8_t bytes[NRIO_BOOT_SPARE_BYTES])
{
    (void)unused;
    return nand_load_page(page, true) && nand_read_spare(bytes);
}

static void add_boot_spare(struct report_page *p)
{
    static const char *const names[] = {"Page 0", "ARM7 p1", "Table p2",
                                        "Table p3", "ARM7 p4", "ARM7 p5"};
    static const char *const states[] = {
        "read failed", "unstable", "all FF", "unrecognized",
        "1918027E match", "1118027E match", "stock match",
    };
    static const char *const comparisons[] = {"not compared", "match", "differ"};
    struct nrio_boot_spare_report report;
    nrio_check_boot_spare(read_spare_record, NULL, &report);
    line(p, "Read twice, no NAND writes.");
    for (unsigned i = 0; i < NRIO_BOOT_SPARE_PAGES; ++i) {
        const char *state = i == 0 && report.page[i] == NRIO_SPARE_OTHER ?
                            "populated" : states[report.page[i]];
        line(p, "%s: %s", names[i], state);
    }
    line(p, "ARM7 copies: %s", comparisons[report.arm7_copies]);
    line(p, "Table overlap: %s", comparisons[report.table_overlap]);
    if (report.arm7_copies == NRIO_SPARE_DIFFER) {
        line(p, "Keep a block 0 backup.");
        line(p, "If boot fails, review");
        line(p, "Advanced NAND tools >");
        line(p, "Restore ARM7 spare.");
        line(p, "Cancel if the cart boots.");
    } else line(p, "Match does not approve write.");
}

static bool read_sector(void *unused, uint32_t lba, uint8_t data[SECTOR])
{
    (void)unused;
    return nrio_recovery_read(lba, 1, data);
}

static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static enum menu_file check_menu(const char *path)
{
    struct stat st;
    if (stat(path, &st)) return errno == ENOENT ? MISSING : READ_ERROR;
    if (!S_ISREG(st.st_mode) || st.st_size < SECTOR) return UNKNOWN_HEADER;
    FILE *f = fopen(path, "rb");
    if (!f) return READ_ERROR;
    uint8_t head[SECTOR];
    bool ok = fread(head, 1, sizeof(head), f) == sizeof(head);
    if (fclose(f) || !ok) return READ_ERROR;
    for (unsigned off = 0x20; off <= 0x30; off += 0x10) {
        uint32_t start = word(head + off), size = word(head + off + 0xc);
        if (start < SECTOR || !size || (uint64_t)start + size > (uint64_t)st.st_size)
            return UNKNOWN_HEADER;
    }
    uint16_t crc = nrio_safe_mode_crc16(head, 0x15e);
    /* The stock xmenu.dat is a compact N-Card ROM. Its header uses the
       same CRC as a normal NDS file, but not the Nintendo logo. */
    if (crc != (head[0x15e] | head[0x15f] << 8)) return UNKNOWN_HEADER;
    return VALID_HEADER;
}

static const char *file_state(enum menu_file state)
{
    static const char *const labels[] = {"not checked", "missing", "header OK", "bad header/size", "read error"};
    return labels[state];
}

static bool matches_asset(const char *path, unsigned asset)
{
    struct nrio_file_id file;
    return nrio_asset_info(asset, &file.bytes, &file.crc) && nrio_file_matches(path, file);
}

static void add_rom(struct report_page *p, const char *name, const struct nrio_boot_rom *rom,
                    const char *legacy)
{
    line(p, "%s", name);
    line(p, " %s", legacy ? legacy : nrio_boot_kind_name(rom->kind));
    if (rom->address) line(p, " ROM %08lX size %lX", (unsigned long)rom->address, (unsigned long)rom->size);
    if (rom->arm7_address) line(p, " ARM7 %08lX", (unsigned long)rom->arm7_address);
    if (rom->handoff == NRIO_HANDOFF_DUAL) line(p, " Universal ARM7 (11 and 19)");
    else if (rom->handoff) line(p, " Handoff %08lX", (unsigned long)rom->handoff);
}

static bool write_report(const char *root, const struct report_page *pages)
{
    if (!root) return false;
    char path[64];
    int n = snprintf(path, sizeof(path), "%s/CHECK-CART.TXT", root);
    FILE *f = n >= 0 && (size_t)n < sizeof(path) ? fopen(path, "a") : NULL;
    if (!f) return false;
    for (unsigned i = 0; i < PAGE_COUNT; ++i)
        for (unsigned j = 0; j < pages[i].count; ++j) fprintf(f, "%s\n", pages[i].line[j]);
    fputs("\nRead-only check. No cart changes.\n\n", f);
    const bool ok = !ferror(f);
    return fclose(f) == 0 && ok;
}

static void print_fingerprint(struct report_page *page, uint32_t sectors,
                              const char *label, uint32_t address, uint32_t bytes)
{
    uint32_t crc;
    enum nrio_boot_fingerprint_status status =
        nrio_boot_fingerprint(read_sector, NULL, sectors, address, bytes, &crc);
    if (status == NRIO_BOOT_HASH_OK)
        line(page, "%s %08lX", label, (unsigned long)crc);
    else {
        static const char *const names[] = {
            "not available", "read failed", "changed on retry", "all FF", "all 00",
        };
        line(page, "%s %s", label, names[status]);
    }
}

static bool boot_tail_changed(struct nrio_boot_rom primary, bool has_gao)
{
    static uint8_t a[PAGE_SIZE], b[PAGE_SIZE], spare[SPARE_SIZE];
    const unsigned lba = NRIO_RAW_BOOT_TAIL_PAGE * SECTORS_PER_PAGE;
    if (!has_gao || !nrio_recovery_read(2, 1, a) || !nrio_boot_tail_layout(a, primary))
        return false;
    if (!nrio_recovery_read(lba, SECTORS_PER_PAGE, a) ||
        !nand_load_page(NRIO_RAW_BOOT_TAIL_PAGE, true) || !nand_read_spare(spare) ||
        !blank_ff(spare, sizeof(spare)) || !nrio_recovery_read(lba, SECTORS_PER_PAGE, b) ||
        !nand_load_page(NRIO_RAW_BOOT_TAIL_PAGE, true) || !nand_read_spare(spare))
        return false;
    return blank_ff(spare, sizeof(spare)) && memcmp(a, b, sizeof(a));
}

static enum nrio_report_action show_report(const struct report_page *pages, bool backup_available,
                                            bool scan_available, const char *root, bool has_next)
{
    unsigned selected = 0, offset = 0, held = 0;
    const bool allow_fat=scan_available && root && !strncmp(root,"sd:/",4) && isDSiMode();
    for (;;) {
        consoleClear();
        const struct report_page *p = &pages[selected];
        struct cart_window window = {0};
        for (unsigned i=1;i<p->count;++i) cart_wrap(&window,offset,p->line[i]);
        const unsigned max_offset = window.count > CART_ROWS ? window.count - CART_ROWS : 0;
        printf("%u/%u  %s\n",selected+1,PAGE_COUNT,p->line[0]);
        for (unsigned i=0;i<CART_ROWS;++i) puts(window.text[i]);
        char scroll[32];
        snprintf(scroll,sizeof scroll,"Up/Dn %u-%u/%u  <> Page",offset+1,offset+CART_ROWS,window.count);
        nrio_button_legend_centered(!selected && has_next ? "A Next B Back L Help R Try" :
                                "L Help  R Retry  A/B Back",
                                max_offset ? scroll : "Left/Right Page",
                                allow_fat ? "X Backup Y NAND START FAT" :
                                backup_available ? "X Backup  Y Scan  SEL 4GiB" :
                                scan_available ? "Y Scan  SEL 4GiB" : "SEL 4GiB probe");
        for (;;) {
            swiWaitForVBlank();
            if (nrio_slot1_changed()) return NRIO_REPORT_BACK;
            scanKeys();
            unsigned key = keysDown();
            if (key & KEY_B) return NRIO_REPORT_BACK;
            if (key & KEY_A) return !selected && has_next ? NRIO_REPORT_NEXT : NRIO_REPORT_BACK;
            if (allow_fat && (key & KEY_START)) {
                nrio_recovery_shutdown();
                nrio_fat_screen();
                SelectBotConsole();
                return NRIO_REPORT_RETRY;
            }
            if (key & KEY_R) return NRIO_REPORT_RETRY;
            if (key & KEY_L) { selected = PAGE_COUNT - 1; offset = 0; break; }
            if (backup_available && (key & KEY_X)) return NRIO_REPORT_BACKUP;
            if (scan_available && (key & KEY_Y)) { nrio_nand_health_ui(root); break; }
            if (key & KEY_SELECT) { nrio_capacity_probe_ui(root); break; }
            unsigned direction=keysHeld() & (KEY_UP | KEY_DOWN);
            if (!direction || (key & (KEY_UP | KEY_DOWN))) held=0;
            else if (++held>=18 && (held-18)%5==0) key|=direction;
            if ((key & KEY_UP) && offset) { --offset; break; }
            if ((key & KEY_DOWN) && offset < max_offset) { ++offset; break; }
            if (key & KEY_LEFT) { selected = (selected + PAGE_COUNT - 1) % PAGE_COUNT; offset = 0; break; }
            if (key & KEY_RIGHT) { selected = (selected + 1) % PAGE_COUNT; offset = 0; break; }
        }
    }
}

enum nrio_report_action nrio_boot_report(const char *root, const struct nrio_raw_info *info, bool save_only,
                                       enum nrio_recovery_followup *next)
{
    if (next) *next = NRIO_FOLLOWUP_NONE;
    /* This UI runs synchronously, including when called by recovery export.
       Keep its page buffer off the small shared DTCM stack. */
    static struct report_page pages[PAGE_COUNT];
    memset(pages, 0, sizeof(pages));
    struct report_page *summary = &pages[0], *nand = &pages[1], *boot = &pages[2], *files = &pages[3];
    struct report_page *spare = &pages[4], *survivors = &pages[5], *help = &pages[6];
    line(help, "What to try next");
    if (info && root && !strncmp(root,"sd:/",4) && isDSiMode()) {
        line(help,"START checks the filesystem.");
        line(help,"SELECT opens the 4 GiB probe.");
    }
    line(help, "");
    line(summary, "Summary");
    line(summary, "");
    line(nand, "NAND and early boot");
    add_last_rom_probe(nand);
    line(boot, "Boot tables");
    line(files, "FAT and menu files");
    line(spare, "Boot spare check");
    line(survivors, "Surviving boot data");
    uint32_t id;
    const enum nrio_cart_probe_state probe = nrio_cart_probe_result(&id);
    if (!info) {
        static const char *const paths[] = {"Direct", "Short", "Stock", "Repeat"};
        static const char *const setup[] = {"not run", "66", "C1 0D21", "C1 0FB0",
                                           "C1 header word", "complete"};
        for (unsigned i = 0; i < NRIO_PROBE_COUNT; ++i) {
            if (i == NRIO_PROBE_SHORT || i == NRIO_PROBE_STOCK) {
                struct nrio_nand_setup_trace trace;
                nrio_nand_setup_trace(&trace, i == NRIO_PROBE_STOCK);
                if (trace.init_stage) {
                    line(nand, "%s %s (%02lX)", paths[i], trace.init_stage,
                         (unsigned long)trace.init_status);
                    if (trace.setup_step)
                        line(nand, "%08lX setup %s", (unsigned long)trace.setup_word,
                             setup[trace.setup_step]);
                }
            }
            uint32_t reply;
            const char *stage = nrio_cart_probe_attempt(i, &reply);
            if (stage) line(nand, "%s %s %08lX", paths[i], stage, (unsigned long)reply);
        }
        if (probe == NRIO_CART_PROBE_FOREIGN) {
            line(summary, "This is not an N-Card.");
            line(nand, "Header CRC valid, not DSGB.");
            line(help, "Insert an N-Card and retry.");
        } else if (probe == NRIO_CART_PROBE_RETRY_UNSTABLE) {
            line(summary, "NAND ID read after setup.");
            line(summary, "Page read failed or changed.");
            line(nand, "Raw ID %08lX", (unsigned long)id);
            line(nand, "Setup retry: unstable read.");
            line(help, "Reseat the cart, then press R.");
        } else if (probe == NRIO_CART_PROBE_ID_CHANGED) {
            line(summary, "NAND ID replies changed.");
            line(summary, "Chip type not confirmed.");
            line(nand, "Probe replies inconsistent.");
            line(help, "Reseat the cart, then press R.");
            line(help, "Share the full probe log.");
        } else if (probe == NRIO_CART_PROBE_UNSUPPORTED) {
            line(summary, "Unrecognized NAND reply.");
            line(summary, "Raw ID %08lX", (unsigned long)id);
            line(summary, "Chip type not confirmed.");
            line(nand, "Raw ID %08lX", (unsigned long)id);
            line(help, "Press R to probe again.");
            line(help, "Note the NAND part number.");
            line(help, "Share the ID and probe log.");
        } else {
            line(summary, "No Slot-1 NAND response.");
            line(summary, "Check cart seating and retry.");
            line(summary, "This alone does not prove");
            line(summary, "the NAND is dead.");
            line(nand, "NAND ID unavailable.");
            if (probe == NRIO_CART_PROBE_RETRY_NO_ID) line(nand, "Setup retry: no valid ID.");
            line(help, "Reseat the cart, then press R.");
            line(help, "If it still won't respond,");
            line(help, "check the Slot-1 contacts");
            line(help, "or try another console.");
        }
        line(boot, "Not checked.");
        line(files, "Not checked.");
        line(spare, "NAND unavailable.");
        line(survivors, "NAND unavailable.");
        const bool manual=next && root && isDSiMode() && !strncmp(root,"sd:/",4) &&
                          probe!=NRIO_CART_PROBE_FOREIGN && nrio_slot1_allowed();
        if (manual) {
            *next=NRIO_FOLLOWUP_MANUAL;
            line(summary,"A  Recovery and setup");
        }
        const bool saved = write_report(root, pages);
        if (save_only) return saved ? NRIO_REPORT_BACK : NRIO_REPORT_SAVE_FAILED;
        return show_report(pages, false, false, root, manual);
    }

    uint32_t erase_pages = nrio_recovery_pages_per_block();
    line(nand, "ID %08lX", (unsigned long)info->nand_id);
    line(nand, "%lu pages per erase block", (unsigned long)erase_pages);
    line(nand, "%lu physical sectors", (unsigned long)info->sectors);
    line(nand, "%s", nrio_cart_probe_used_stock_timing() ? "Probe: stock timing retry" :
         probe == NRIO_CART_PROBE_RETRY_READY ? "Probe: header-only setup retry" :
         "Probe: direct NAND ID");
    uint32_t card_type;
    bool has_gao = false;
    struct nrio_gao_identity gao;
    enum early_state early = check_early(erase_pages, &card_type, &gao, &has_gao);
    line(nand, "");
    line(nand, "%s", early == ERASED ? "Block 0 is all FF." : early == KNOWN_HEADER
                    ? "DSGB boot header found." : early == NO_READ
                    ? "Early NAND read failed." : early == UNSTABLE_MAIN
                    ? "Main NAND changed on retry." : "Unknown early main data.");
    if (early == ERASED) line(nand, "Main and spare both erased.");
    if (has_gao) {
        line(nand, "GAO save pair %02X %02X", gao.save_pair[0], gao.save_pair[1]);
        line(nand, "GAO trailer byte %02X", gao.trailer);
        if (gao.writer_selector == 3) line(nand, "DLL pair: 3/default");
        else if (gao.writer_selector) line(nand, "DLL pair: selector %u", gao.writer_selector);
        else line(nand, "DLL pair: unknown");
    }
    add_boot_spare(spare);

    if (early == KNOWN_HEADER) {
        line(nand, "ASIC setup word %08lX", (unsigned long)card_type);
        const size_t bytes = NRIO_MAIN_MARKER_PROBE_PAGES * PAGE_RECORD_SIZE;
        uint8_t *records = malloc(bytes);
        if (records) {
            enum nrio_main_marker_status marker = nrio_recovery_probe_main_marker(records, bytes);
            free(records);
            line(nand, "%s", marker == NRIO_MARKER_ORIGINAL ? "Main ARM9 marker: supported" :
                            marker == NRIO_MARKER_PATCHED ? "Main ARM9 marker: patched" :
                            marker == NRIO_MARKER_READ_ERROR ? "Main ARM9 marker: read failed" :
                            "Main ARM9 marker: unknown");
        }
    }

    struct nrio_boot_rom first = nrio_inspect_primary_route(info->sectors);
    if (first.kind == NRIO_BOOT_UNKNOWN && first.address > NRIO_RAW_SECONDARY_TABLE) {
        const uint32_t direct_size = nrio_srl_direct_ds(first.address, info->sectors);
        if (direct_size) {
            first.kind = NRIO_BOOT_DIRECT_DS;
            first.size = direct_size;
        }
    }
    /* Some single-game carts have a repeated marker where nrioTool would
       normally look for a second map. It is not a verified DS ROM header. */
    bool game_marker = false;
    if (first.kind == NRIO_BOOT_UNKNOWN && first.address == NRIO_RAW_SECONDARY_TABLE) {
        uint8_t sector[SECTOR];
        if (read_sector(NULL, first.address / SECTOR, sector)) {
            game_marker = true;
            for (unsigned i = 0; i < 32; i += 8)
                game_marker &= !memcmp(sector + i, "<<GAME>>", 8);
        }
    }
    const bool primary_occupies_secondary = nrio_report_primary_occupies_secondary(first, game_marker);
    struct nrio_boot_rom second = {.kind = NRIO_BOOT_UNKNOWN};
    if (!primary_occupies_secondary)
        second = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info->sectors);
    if (second.kind == NRIO_BOOT_UDISK) {
        enum nrio_udisk_capture capture = nrio_identify_udisk_capture(read_sector, NULL, info->sectors);
        if (capture == NRIO_UDISK_CAPTURE_FIRE8)
            line(boot, "Fire Link 8G map (rev 1).");
        else if (capture == NRIO_UDISK_CAPTURE_FIRE16)
            line(boot, "Fire Link 16G map match.");
    }
    const char *primary_label = nrio_legacy_xulu_label(read_sector, NULL, info->sectors, &first);
    const char *secondary_label = nrio_legacy_xulu_label(read_sector, NULL, info->sectors, &second);
    add_rom(boot, "Primary 0x8000", &first, primary_label);
    struct nrio_safe_mode_identity safe;
    if (nrio_safe_mode_identity(info->sectors, &first, &safe)) {
        line(boot, " Safe ARM9 CRC %08lX", (unsigned long)safe.arm9_crc);
        const char *sample = nrio_archive_safe_mode(safe.arm9_crc);
        if (sample) line(boot, " ARM9 match: %s", sample);
        if (safe.usb_pid_mismatch)
            line(boot, " USB PIDs differ: %04X/%04X", safe.usb_pid, safe.other_pid);
        else if (safe.usb_descriptors)
            line(boot, " USB 6666:%04X (%u copies)", safe.usb_pid, safe.usb_descriptors);
    }
    if (game_marker)
        line(boot, "0x40000 has a <<GAME>> marker.");
    else if (primary_occupies_secondary)
        line(boot, "0x40000 holds the primary ROM.");
    else
        add_rom(boot, "Secondary 0x40000", &second, secondary_label);
    enum nrio_udisk_layout udisk = primary_occupies_secondary ? NRIO_UDISK_LAYOUT_UNKNOWN :
        nrio_udisk_classify(read_sector, NULL, info->sectors);
    const char *version = udisk == NRIO_UDISK_LAYOUT_STOCK_145 ? "uDisk 1.45 recognized" :
                          udisk == NRIO_UDISK_LAYOUT_LEGACY_123 ? "uDisk 1.23 recognized" :
                          first.kind == NRIO_BOOT_XULU || second.kind == NRIO_BOOT_XULU ?
                          "Hidden XuluMenu header found" :
                          first.kind == NRIO_BOOT_UDISK || second.kind == NRIO_BOOT_UDISK ?
                          "uDisk-like header found" : "uDisk version unrecognized";
    if (udisk == NRIO_UDISK_LAYOUT_UNKNOWN) {
        const struct nrio_udisk_archive *archive = primary_occupies_secondary ? NULL :
            nrio_identify_archived_udisk(read_sector, NULL, info->sectors, NRIO_RAW_SECONDARY_TABLE);
        const bool secondary_archive = archive != NULL;
        if (!archive) archive = nrio_identify_archived_udisk(read_sector, NULL, info->sectors,
                                                            NRIO_RAW_PRIMARY_TABLE);
        if (archive) {
            version = archive->name;
            line(boot, "%s archive match", secondary_archive ? "Secondary" : "Primary");
        }
    }
    const char *legacy = secondary_label ? secondary_label : primary_label;
    if (legacy && udisk == NRIO_UDISK_LAYOUT_UNKNOWN) {
        version = legacy;
        line(boot, "XuluMenu sample match only");
    } else {
        line(boot, "%s", version);
    }
    static struct nrio_fireline_layout fireline;
    nrio_fireline_inspect(read_sector, NULL, info->sectors, &fireline);
    if (fireline.dumpable)
        line(boot, "FireLine OS at %08lX", (unsigned long)fireline.os_address);
    else if (fireline.known_os || fireline.known_dir)
        line(boot, "FireLine map inconclusive.");
    else if (first.kind == NRIO_BOOT_DIRECT_DS || game_marker)
        line(boot, "Direct-boot DS layout.");
    line(survivors, "Legacy OS map %s", fireline.known_os ? "matched" : "unconfirmed");
    line(survivors, "Legacy directory %s", fireline.known_dir ? "matched" : "unconfirmed");

    line(survivors, "Read twice, standard CRC32");
    if (erase_pages == 64)
        print_fingerprint(survivors, info->sectors, "020000 sector", 0x20000, SECTOR);
    print_fingerprint(survivors, info->sectors, "040000 sector", 0x40000, SECTOR);
    print_fingerprint(survivors, info->sectors, "040000 128 KiB", 0x40000, 0x20000);
    print_fingerprint(survivors, info->sectors, "080000 sector", 0x80000, SECTOR);
    if (second.address && second.address != 0x80000 && second.address >= 0x60000 &&
        second.address % 0x4000 == 0) {
        line(survivors, "Mapped sector %08lX", (unsigned long)second.address);
        print_fingerprint(survivors, info->sectors, "CRC", second.address, SECTOR);
    }
    if (root && !save_only && secondary_label && second.address == 0x80000) {
        char path[64];
        int n = snprintf(path, sizeof path, "%s/udisk.nds", root);
        if (n > 0 && (size_t)n < sizeof path) {
            puts("Comparing uDisk dump...");
            line(survivors, "%s", nrio_compare_udisk_dump(read_sector, NULL, info->sectors, path));
        }
    }
    line(survivors, "Match does not approve write.");

    const bool unstable_tail = early == KNOWN_HEADER && boot_tail_changed(first, has_gao);
    if (unstable_tail) line(nand, "Page 0xF main reads differ.");

    enum fat_state fat;
    struct nrio_fat_check map = {0};
    line(files, "Driver: NRIO C (read only)");
    enum menu_file menu = NOT_CHECKED, autorun = NOT_CHECKED;
    bool dsystem = false, dsystem_missing = false, bundled_menu = false;
    const char *autorun_name = NULL;
    consoleClear();
    puts("Check Cart\n\nChecking FAT read only...");
    /* The table preflight avoids calling the legacy FAT driver on a
       missing map. Mount a separate read-only copy, never the SD volume. */
    enum nrio_cart_filesystem fs_status = nrioTool_check_report_filesystem(&map);
    if (fs_status == NRIO_CART_FS_PROBE_FAILED) fat = PROBE_LOST;
    else if (fs_status != NRIO_CART_FS_READY) fat = MISSING_MAP;
    else if (!nrioTool_mount_report_cart()) fat = MOUNT_FAILED;
    else {
        fat = MOUNTED;
        line(files, "FAT mounted read only.");
        struct stat st;
        if (!stat("cart:/DSYSTEM", &st)) dsystem = S_ISDIR(st.st_mode);
        else dsystem_missing = errno == ENOENT;
        line(files, "DSYSTEM: %s", dsystem ? "found" : dsystem_missing ? "missing" : "not a readable directory");
        menu = check_menu("cart:/xmenu.dat");
        const char *kind = file_state(menu);
        if (menu != MISSING && menu != READ_ERROR) {
            struct nrio_xulu_manifest manifest;
            bundled_menu = nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST, &manifest, sizeof manifest) &&
                           nrio_file_matches("cart:/xmenu.dat", (struct nrio_file_id){manifest.menu_bytes, manifest.menu_crc});
            if (bundled_menu) { kind = "Bundled XuluMenu"; menu = VALID_HEADER; }
            else if (nrio_match_xulu_wrapper("cart:/xmenu.dat", nrio_legacy_xulu, NULL)) { kind = "XuluMenu"; menu = VALID_HEADER; }
            else if (matches_asset("cart:/xmenu.dat", NRIO_ASSET_XMENU)) { kind = "stock XMenu"; menu = VALID_HEADER; }
        }
        line(files, "xmenu.dat: %s", kind);
        line(files, "xmenu.nds: %s", file_state(check_menu("cart:/xmenu.nds")));
        static const char *const paths[] = { "cart:/autorun1.nds", "cart:/autorun2.nds", "cart:/autorun3.nds" };
        for (unsigned i = 0; i < 3; ++i) {
            enum menu_file state = check_menu(paths[i]);
            if (state != MISSING) {
                autorun = state;
                autorun_name = paths[i] + 6;
                break;
            }
        }
        if (autorun_name) line(files, "%s: %s", autorun_name, file_state(autorun));
        else line(files, "No autorun override.");
        struct statvfs fs;
        if (!statvfs("cart:/", &fs)) {
            uint64_t free = (uint64_t)fs.f_bavail * (fs.f_frsize ? fs.f_frsize : fs.f_bsize);
            line(files, "%lu MiB free", (unsigned long)(free >> 20));
        }
        nrioTool_unmount_setup_cart();
    }
    if (fat == MOUNTED && !save_only) {
        puts("Checking game map space...");
        enum nrio_map_status maps=nrio_game_maps(NULL);
        const char *status=maps==NRIO_MAP_READY ? "Game map space available." :
            maps==NRIO_MAP_LEGACY ? "Old data in game map space." :
            maps==NRIO_MAP_ERROR ? "Game map read failed." : "Game map space unverified.";
        line(summary,"%s",status);
        line(files,"%s",status);
        if (maps==NRIO_MAP_LEGACY) {
            line(summary,"Guided Setup: prepare maps.");
            line(help,"Prepare game maps in setup.");
            line(help,"No format needed.");
        }
    }
    if (fat != MOUNTED) line(files, "%s", fat_failure(fat, &map));
    if (fat != PROBE_LOST) {
        if (map.map_address) line(files, "Map candidate %08lX", (unsigned long)map.map_address);
        line(files, "Markers %u  Rejected %u", map.markers, map.rejected);
        if (map.read_errors) line(files, "Map read failures %u", map.read_errors);
    }

    if (early == ERASED) {
        line(summary, "NAND responds. Block 0 erased.");
        line(summary, "Restore a verified block-0");
        line(summary, "backup if you have one.");
    } else if (early == UNSTABLE_MAIN) {
        line(summary, "NAND ID OK, reads disagree.");
        line(summary, "Save a report before repair.");
    } else if (early == NO_READ) {
        line(summary, "NAND ID OK, main read failed.");
        line(summary, "Retry or save read-only dumps.");
    } else if (early == UNKNOWN_MAIN) {
        line(summary, "Main data or layout unknown.");
        line(summary, "See NAND and early boot.");
    } else if (first.kind == NRIO_BOOT_READ_ERROR) {
        line(summary, first.address ? "Mapped boot data read failed." : "Primary table read failed.");
        line(summary, "See Boot tables for details.");
    } else if (game_marker) {
        line(summary, "Single-game layout marker.");
        line(summary, "Firmware route unverified.");
    } else if (first.kind == NRIO_BOOT_ERASED || first.kind == NRIO_BOOT_SKIPPED ||
               first.kind == NRIO_BOOT_UNKNOWN) {
        line(summary, "Main NAND header found.");
        line(summary, first.kind == NRIO_BOOT_ERASED ? "Primary table is erased." :
                       first.kind == NRIO_BOOT_SKIPPED ? "Primary table marked QAFE." : "Primary route unrecognized.");
        line(summary, "See Boot tables for details.");
    } else if (first.kind == NRIO_BOOT_DIRECT_DS) {
        line(summary, "Direct boot DS ROM found.");
        line(summary, "uDisk/FAT may be absent.");
    } else if (first.kind != NRIO_BOOT_UDISK && first.kind != NRIO_BOOT_XULU && !primary_label && second.kind == NRIO_BOOT_ERASED) {
        line(summary, "Secondary boot table is blank.");
        line(summary, "Safe mode may have no uDisk.");
    } else {
        line(summary, "%s", version);
    }
    if (fat != MOUNTED) line(summary, "%s", fat_failure(fat, &map));
    else {
        line(summary, "FAT mounted read only.");
        if (menu != VALID_HEADER) line(summary, "xmenu.dat: %s", file_state(menu));
        else if (bundled_menu) line(summary, "XuluMenu matches this build.");
        else line(summary, "xmenu.dat header looks OK.");
        if (autorun_name) line(summary, "Autorun file: %s", autorun_name);
        if (dsystem_missing) line(summary, "DSYSTEM is missing.");
        else if (!dsystem) line(summary, "Check the DSYSTEM folder.");
        if (menu == MISSING) line(summary, "Menu file setup needed.");
    }
    line(summary, "");
    const enum nrio_recovery_followup suggested = nrio_check_cart_next((struct nrio_check_cart_findings){
        .independent_storage = root != NULL, .known_header = early == KNOWN_HEADER,
        .unstable_tail = unstable_tail,
        .no_map_cleanly = fat == MISSING_MAP && !map.markers && !map.read_errors && !map.rejected,
        .direct_game = first.kind == NRIO_BOOT_DIRECT_DS && first.address == NRIO_RAW_SECONDARY_TABLE,
        .known_firmware = udisk == NRIO_UDISK_LAYOUT_STOCK_145 || second.kind == NRIO_BOOT_XULU ||
                          first.kind == NRIO_BOOT_XULU,
        .fat_mounted = fat == MOUNTED, .menu_files_missing = menu == MISSING || dsystem_missing,
        .autorun = autorun_name != NULL,
        .guide_available = root && !strncmp(root,"sd:/",4) && isDSiMode(),
        .read_error = first.kind==NRIO_BOOT_READ_ERROR || second.kind==NRIO_BOOT_READ_ERROR ||
                      udisk==NRIO_UDISK_LAYOUT_READ_ERROR || fat==PROBE_LOST ||
                      map.read_errors || map.rejected || menu==READ_ERROR || autorun==READ_ERROR,
        .menu_unknown = menu==UNKNOWN_HEADER || (fat==MOUNTED && !dsystem && !dsystem_missing),
    });
    switch (suggested) {
        case NRIO_FOLLOWUP_GUIDE: line(summary, "A  Guided Setup: check layout"); break;
        case NRIO_FOLLOWUP_READY: line(summary, "A  Guided Setup: keep files"); break;
        case NRIO_FOLLOWUP_MANUAL: line(summary, "A  Recovery and setup"); break;
        case NRIO_FOLLOWUP_PADDING: line(summary, "Next: Repair boot padding."); break;
        case NRIO_FOLLOWUP_CONVERT: line(summary, "Next: Review cart conversion."); break;
        case NRIO_FOLLOWUP_FORMAT: line(summary, "Next: Review Quick Format."); break;
        case NRIO_FOLLOWUP_MENU_FILES: line(summary, "Next: Review XMenu file setup."); break;
        default: break;
    }
    if (next) *next = suggested;
    if (fat == MOUNTED && menu == VALID_HEADER) line(summary, "Boot has not been tested.");

    if (early == ERASED) {
        line(help, "Block 0 needs boot data.");
        line(help, "Use a verified same-cart");
        line(help, "backup if you have one.");
        if (root) line(help, "X checks a saved backup.");
        line(help, "See Surviving boot data.");
        line(help, "Formatting won't fix boot.");
    } else if (early == NO_READ || early == UNSTABLE_MAIN || first.kind == NRIO_BOOT_READ_ERROR ||
               fat == PROBE_LOST || (fat == MISSING_MAP && map.read_errors)) {
        line(help, "Reseat cart, then R to retry.");
        line(help, "Y scans for NAND read errors.");
        line(help, "Save readable data before");
        line(help, "attempting a repair.");
    } else if (game_marker || first.kind == NRIO_BOOT_DIRECT_DS) {
        line(help, "Save a raw dump before repair.");
        line(help, "Don't format to test boot.");
    } else if (fat != MOUNTED) {
        line(help, "R retries the read-only check.");
        line(help, "Y scans for NAND read errors.");
        line(help, "See FAT page for map details.");
        line(help, "Save a raw dump before repair.");
        line(help, "Don't format to test a mount.");
    } else if (menu == UNKNOWN_HEADER) {
        line(help, "Unrecognized xmenu.dat.");
        line(help, "Keep a copy before replacing.");
        line(help, "No format needed.");
    } else if (menu == MISSING) {
        line(help, "FAT works. Check menu files.");
        line(help, "Open uDisk setup to copy");
        line(help, "working XMenu files.");
        line(help, "No format needed for that.");
    } else if (menu == READ_ERROR) {
        line(help, "xmenu.dat could not be read.");
        line(help, "R retries. Y scans the NAND.");
        line(help, "Back up readable files first.");
    } else {
        if (autorun_name) line(help, "Check the autorun override.");
        if (!dsystem) line(help, "Check the DSYSTEM folder.");
        line(help, "Try booting from System Menu.");
        line(help, "See Boot tables if it hangs.");
    }
    const bool saved = write_report(root, pages);
    if (save_only) return saved ? NRIO_REPORT_BACK : NRIO_REPORT_SAVE_FAILED;
    return show_report(pages, root != NULL, true, root, next && suggested != NRIO_FOLLOWUP_NONE);
}
