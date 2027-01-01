#define _POSIX_C_SOURCE 200809L
/* Replay conversion against local raw-main, spare, safe ROM and stock uDisk fixtures.
   The ROM and dump fixtures are supplied locally and aren't redistributed. */
#include "recovery/region-recovery.h"
#include "recovery/recovery-ui.h"
#include "recovery_nand/raw_nand.h"
#include "common/assets/bundle-assets.h"
#include "udisk/updater.h"
#include "udisk/menu/udisk-upgrade-check.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/wait.h>

enum { END = 0x140000, MAX_PAGES = END / PAGE_SIZE, STORAGE = MAX_PAGES * PAGE_RECORD_SIZE };
static uint8_t flash[STORAGE], before[STORAGE], main_dump[END], workspace[NRIO_RAW_WORKSPACE_BYTES];
static uint8_t stock[0xc0000], blank_map[UDISK_MAP_BYTES];
static uint8_t snapshot_buffer[NRIO_RAW_WORKSPACE_BYTES], work[NRIO_RAW_WORKSPACE_BYTES];
static struct nrio_raw_write_error error;
static uint32_t pages, loaded, erase_order[12], erases;
static bool backup_ready, fail_verify, allow_write, reservation_verified;
static unsigned reservation_checks;
static bool lose_reservation;
static unsigned failed_stage, failed_page;
static unsigned fail_final_lba;

// Exit without closing session streams. This models process loss, not
// physical SD cache loss or a torn NAND cell.
enum cut_point { NO_CUT, AFTER_ERASE, DURING_PROGRAM, BEFORE_FINAL };
static enum cut_point cut;
static unsigned cut_block;
static const uint8_t *cut_original;

static void interrupt_writer(void)
{
    assert(backup_ready && erases);
    assert(!memcmp(flash,cut_original,0x40000 / PAGE_SIZE * PAGE_RECORD_SIZE));
    if (cut != BEFORE_FINAL)
        assert(!memcmp(flash,cut_original,0x80000 / PAGE_SIZE * PAGE_RECORD_SIZE));
    _exit(73);
}


static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
bool nand_load_page(u32 page, bool spare)
{
    (void)spare;
    assert(page < MAX_PAGES);
    if (failed_stage == NRIO_RAW_WRITE_VERIFY_READ && page == failed_page && erases &&
        erase_order[erases-1] == page / pages * pages * PAGE_SIZE) return false;
    loaded = page;
    return true;
}
bool nand_read_sector(u32 column, u8 *out)
{
    memcpy(out, flash + loaded * PAGE_RECORD_SIZE + column * SECTOR_SIZE, SECTOR_SIZE);
    if (fail_verify && erases && loaded == 0x80000 / PAGE_SIZE && !column) out[0] ^= 1;
    return true;
}
bool nand_read_spare(u8 *out)
{
    memcpy(out, flash + loaded * PAGE_RECORD_SIZE + PAGE_SIZE, SPARE_SIZE);
    if (failed_stage == NRIO_RAW_WRITE_VERIFY_DATA && loaded == failed_page && erases &&
        erase_order[erases-1] == loaded / pages * pages * PAGE_SIZE) out[SPARE_SIZE-1] ^= 1;
    return true;
}
bool nand_erase_block(u32 page)
{
    assert(allow_write && backup_ready && !(page % pages));
    assert(erases < sizeof(erase_order) / sizeof(*erase_order));
    erase_order[erases++] = page * PAGE_SIZE;
    if (failed_stage == NRIO_RAW_WRITE_ERASE && page == failed_page) return false;
    memset(flash + page * PAGE_RECORD_SIZE, 0xff, pages * PAGE_RECORD_SIZE);
    if (cut == AFTER_ERASE && erases == cut_block + 1) interrupt_writer();
    return true;
}
bool nand_program_page(u32 page, const u8 *in)
{
    assert(erases && page >= erase_order[erases - 1] / PAGE_SIZE &&
           page < erase_order[erases - 1] / PAGE_SIZE + pages);
    if (failed_stage == NRIO_RAW_WRITE_PROGRAM && page == failed_page) return false;
    if (cut == DURING_PROGRAM && erases == cut_block + 1) {
        memcpy(flash + page * PAGE_RECORD_SIZE, in, PAGE_SIZE/2);
        interrupt_writer();
    }
    memcpy(flash + page * PAGE_RECORD_SIZE, in, PAGE_RECORD_SIZE);
    return true;
}
uint32_t nrio_recovery_pages_per_block(void) { return pages; }
static unsigned fail_header_read;
static bool fpga_anchors, wide_menu;
static uint8_t menu_tail[0x40000];
bool nrio_recovery_read(uint32_t sector, uint32_t count, void *out)
{
    if (fail_final_lba && erases && sector == fail_final_lba) {
        fail_final_lba = 0;
        return false;
    }
    if (sector == 0x80000 / SECTOR_SIZE && fail_header_read && !--fail_header_read)
        return false;
    // The secondary ARM7 code is outside the capture. Its header defines
    // this range, and classification uses the known secondary header.
    if (fpga_anchors && sector==0x16f800/SECTOR_SIZE && count==1) {
        memset(out,255,SECTOR_SIZE);
        return true;
    }
    if (wide_menu && sector>=END/SECTOR_SIZE) {
        assert(sector+count<=(END+sizeof menu_tail)/SECTOR_SIZE);
        memcpy(out,menu_tail+sector*SECTOR_SIZE-END,count*SECTOR_SIZE);
        return true;
    }
    assert(sector + count <= END / SECTOR_SIZE);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t at = sector + i;
        memcpy((uint8_t *)out + i * SECTOR_SIZE,
               flash + at / 4 * PAGE_RECORD_SIZE + at % 4 * SECTOR_SIZE, SECTOR_SIZE);
    }
    return true;
}
bool nrio_recovery_verify_udisk_reservation(uint32_t end)
{
    assert(end == 0x140000);
    ++reservation_checks;
    return reservation_verified;
}

bool nrio_recovery_read_snapshot(uint32_t lba, void *out, uint32_t bytes)
{
    assert(lba % (pages * 4) == 0 && bytes == pages * PAGE_RECORD_SIZE);
    return read_block_snapshot(lba / 4, pages, out, &error);
}
bool nrio_recovery_patch_snapshot(uint32_t lba, const void *snapshot,
                                  const struct nrio_sector_patch *patches, uint32_t count,
                                  bool install, bool padding)
{
    return patch_block_snapshot(lba / 4, pages, work, snapshot, patches, count, install, padding, &error);
}
bool nrio_recovery_patch_udisk_snapshot(uint32_t lba, const void *snapshot,
                                       const struct nrio_sector_patch *patches, uint32_t count,
                                       bool install)
{
    return patch_udisk_block_snapshot(lba / 4, pages, work, snapshot, patches, count, install, &error);
}
uint32_t nrio_recovery_planned_crc(void)
{
    return nrio_update_crc32(UINT32_MAX, work, pages * PAGE_RECORD_SIZE);
}
bool nrio_recovery_restore_session_block(uint32_t lba, const uint8_t *backup, uint32_t current_crc)
{
    return restore_session_block(lba / 4, pages, work, backup, current_crc, &error);
}
void nrio_recovery_get_write_error(struct nrio_raw_write_error *out) { *out = error; }
bool nrio_confirm_padding_erase(void) { abort(); }
static uint32_t fixture_disk_crc;
static char damage_file[96];
static unsigned change_after_confirm;
enum file_fault { FLIP_LAST, FLIP_CHUNK, REMOVE_FILE, REPLACE_FILE, APPEND_BYTE, SHORTEN_FILE };
static enum file_fault fault;
static unsigned fault_chunk;
#ifdef NRIO_TEST_DISK_PANEL
static bool legacy_review, legacy_warning, legacy_complete, legacy_repeat;
void nrio_disk_panel(const char *title, const char *text, bool final)
{
    if ((final && !strcmp(title,"Review passed")) ||
        (!final && (!strcmp(title,"Install " NRIO_XULUDISK_LABEL) ||
                    !strcmp(title,"Sunny Flash recovery")))) {
        char target[32];
        snprintf(target,sizeof target,"Target CRC\t%08lX\n",(unsigned long)fixture_disk_crc);
        assert(!strncmp(text,target,strlen(target)));
        unsigned rows=1;
        for (const char *line=text; *line; ++line) rows+=*line=='\n';
        assert(rows<=7);
    }
    if (final && !strcmp(title,"Review passed") && strstr(text,"DS-Linker 1.23O"))
        legacy_review = strstr(text,"uDisk 1.45") && strstr(text,"Back up files") &&
                        strstr(text,"Format old FAT after install") && strstr(text,"erases files and saves");
    if (!final && strstr(text,"Save status unknown"))
        legacy_warning = strstr(text,"Verify files and saves") && strstr(text,"Format old FAT after install") &&
                         strstr(text,"erases files and saves") && strstr(text,"region-");
    if (final && !strcmp(title,"Write complete") && strstr(text,"Legacy FAT"))
        legacy_complete = strstr(text,"Quick Format") && strstr(text,"install XuluMenu");
    if (final && strstr(text,"Already installed and verified") && strstr(text,"uDisk 1.45 FAT"))
        legacy_repeat = true;
}
#endif
bool nrio_confirm_write(void)
{
    backup_ready = true;
    if (lose_reservation) reservation_verified=false;
    if (change_after_confirm) {
        flash[change_after_confirm] ^= 1;
        change_after_confirm = 0;
    }
    if (damage_file[0]) {
        if (fault == REMOVE_FILE || fault == REPLACE_FILE) {
            assert(!unlink(damage_file));
            if (fault == REPLACE_FILE) {
                FILE *f = fopen(damage_file, "wb");
                assert(f && fwrite("bad", 1, 3, f) == 3 && !fclose(f));
            }
        } else if (fault == APPEND_BYTE) {
            FILE *f = fopen(damage_file, "ab");
            assert(f && fputc(0xff, f) != EOF && !fclose(f));
        } else if (fault == SHORTEN_FILE) {
            assert(!truncate(damage_file, 512));
        } else {
            FILE *f = fopen(damage_file, "r+b");
            assert(f);
            if (fault == FLIP_CHUNK)
                assert(!fseek(f, fault_chunk * UDISK_ALLOCATION_BYTES + 1, SEEK_SET));
            else
                assert(!fseek(f, -1, SEEK_END));
            int last = fgetc(f);
            assert(last != EOF && !fseek(f, -1, SEEK_CUR));
            assert(fputc(last ^ 1, f) != EOF && !fclose(f));
        }
        fault = FLIP_LAST;
        damage_file[0] = 0;
    }
    return allow_write;
}
void nrio_region_screen(const char *title)
{
    if (cut == BEFORE_FINAL && !strcmp(title,"Final verification")) interrupt_writer();
    puts(title);
}

uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *data, size_t size)
{
    while (size--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return crc;
}
static bool bad_stage;
/* Use the same raw stock payload that the build embeds. */
bool nrio_asset_expand(unsigned id, void *out, size_t length)
{
    if (id == NRIO_ASSET_STAGE2) {
        FILE *file = fopen("stage2.bin", "rb");
        if (!file) return false;
        assert(length == 0x14600 && fread(out,1,length,file)==length && !fclose(file));
        if (bad_stage) ((uint8_t *)out)[0x220] ^= 1;
        return true;
    }
    assert(id < NRIO_ASSET_UDISK_CHUNKS && length == UDISK_ALLOCATION_BYTES);
    memcpy(out, stock + id * UDISK_ALLOCATION_BYTES, length);
    return true;
}
static void load_fixture(const char *path, void *out, size_t bytes)
{
    FILE *f = fopen(path, "rb");
    assert(f && fread(out, 1, bytes, f) == bytes && fclose(f) == 0);
}
static void reset(bool write, bool corrupt)
{
    memcpy(flash, before, STORAGE);
    memset(&error, 0, sizeof(error));
    erases = 0;
    backup_ready = false;
    allow_write = write;
    fail_verify = corrupt;
    failed_stage = 0;
    fail_final_lba = 0;
}
static unsigned next_region(const char *root)
{
    char path[100];
    struct stat st;
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(path, sizeof(path), "%s/region-%03u", root, i);
        if (stat(path, &st)) return i;
    }
    abort();
}

static size_t fixture_disk_size;

static void identify_fixture(const char *disk)
{
    FILE *file = fopen(disk, "rb");
    assert(file);
    memset(main_dump, 255, sizeof stock);
    fixture_disk_size = fread(main_dump, 1, sizeof stock, file);
    assert(fixture_disk_size >= 512 && fgetc(file) == EOF && !ferror(file) && !fclose(file));
    fixture_disk_crc = nrio_update_crc32(UINT32_MAX, main_dump, sizeof stock) ^ UINT32_MAX;
    assert(fixture_disk_crc == NRIO_XULUDISK_CRC || !memcmp(main_dump + 0x170, "XULUDISK", 8));
}

static void copy_image(const char *source, const char *target)
{
    FILE *in = fopen(source, "rb"), *out = fopen(target, "wb");
    assert(in && out);
    uint8_t buffer[512];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), in)) != 0)
        assert(fwrite(buffer, 1, n, out) == n);
    assert(!ferror(in) && !fclose(in) && !fclose(out));
}

static void map_fixture(const char *path, unsigned table, unsigned start, unsigned limit)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t size = fread(main_dump + start, 1, limit, f);
    assert(size && fgetc(f) == EOF && !ferror(f) && !fclose(f));
    assert(size >= 512 && word(main_dump + start + 0x80) <= size);
    for (unsigned offset = 0; offset < limit; offset += 0x4000) {
        for (unsigned j = 0; j < 4; ++j)
            main_dump[table + offset / 0x4000 * 4 + j] = (start + offset) >> (8 * j);
    }
}

static unsigned raw_offset(unsigned address)
{
    return address / PAGE_SIZE * PAGE_RECORD_SIZE + address % PAGE_SIZE;
}

// The stock fixture spans five allocations. On 64-page carts the sixth
// allocation is staged first on install. Stock return uses ascending order.
static unsigned payload_address(unsigned index, bool installing)
{
    if (installing && pages==64) index=index ? index-1 : 5;
    return 0x80000 + index*pages*PAGE_SIZE;
}

static void check_backup_order(const char *root, unsigned session, const struct nrio_raw_info *info,
                               const uint8_t *original, bool installing, const unsigned *order)
{
    char path[96];
    snprintf(path, sizeof path, "%s/region-%03u/blocks.bin", root, session);
    FILE *f = fopen(path, "rb");
    uint8_t tag[12];
    assert(f && fread(tag, 1, sizeof tag, f) == sizeof tag && !memcmp(tag, "NRIOREG1", 8));
    unsigned blocks = sizeof stock / (pages * PAGE_SIZE);
    assert(word(tag + 8) == blocks + 1);
    for (unsigned i = 0; i <= blocks; ++i) {
        unsigned address = order ? order[i] : i == blocks ? 0x40000 : payload_address(i,installing);
        uint32_t header[4];
        assert(fread(header, 1, sizeof header, f) == sizeof header);
        assert(header[0] == address / SECTOR_SIZE && header[1] == info->nand_id);
        assert(header[2] == info->workspace_bytes && header[2] <= sizeof workspace);
        assert(fread(workspace, 1, header[2], f) == header[2]);
        assert(!memcmp(workspace, original + raw_offset(address), header[2]));
        assert(header[3] == nrio_update_crc32(UINT32_MAX, workspace, header[2]));
    }
    assert(fgetc(f) == EOF && !ferror(f) && !fclose(f));
}

static void check_region_backup(const char *root, unsigned session, const struct nrio_raw_info *info,
                                const uint8_t *original, bool installing)
{
    check_backup_order(root,session,info,original,installing,NULL);
}

static int check_xuludisk(const char *safe, const char *disk, const char *payload)
{
    if (payload) load_fixture(payload, stock, sizeof stock);
    memset(main_dump, 0xff, sizeof(main_dump));
    map_fixture(safe, 0x8000, 0x20000, 0x20000);
    map_fixture(disk, 0x40000, 0x80000, sizeof(stock));
    uint32_t allocations[UDISK_ALLOCATION_COUNT];
    for (unsigned i = 0; i < UDISK_ALLOCATION_COUNT; ++i)
        allocations[i] = i < 6 ? 0x80000 + i * UDISK_ALLOCATION_BYTES : UINT32_MAX;
    udisk_build_secondary_chunk(allocations, main_dump + 0x40000);
    memset(before, 0xff, sizeof(before));
    for (unsigned i = 0; i < MAX_PAGES; ++i)
        memcpy(before + i * PAGE_RECORD_SIZE, main_dump + i * PAGE_SIZE, PAGE_SIZE);
    for (pages = 64; pages <= 128; pages *= 2) {
        const struct nrio_raw_info info = {0x40000, pages * PAGE_RECORD_SIZE, 0x2555d5ec};
        reset(true, false);
        assert(nrio_inspect_boot(0x8000, info.sectors).kind == NRIO_BOOT_PATCHED);
        assert(nrio_inspect_boot(0x40000, info.sectors).kind == NRIO_BOOT_COMPACT);
        if (payload) assert(nrio_setup_target_for(&info)==NRIO_SETUP_FORMAT);
        // The repair action and a stock install without backup storage must refuse.
        nrio_install_region("replay", &info, snapshot_buffer, true, false);
        nrio_install_region(NULL, &info, snapshot_buffer, true, true);
        assert(!backup_ready && !erases && !memcmp(flash, before, STORAGE));
        // First read succeeds during inspection, then the layout probe fails.
        fail_header_read = 2;
        nrio_install_region("replay", &info, snapshot_buffer, true, true);
        assert(!fail_header_read && !backup_ready && !erases && !memcmp(flash, before, STORAGE));
        if (!payload) continue;

        // Changed primary, map, footer, fingerprints, body and padding.
        const unsigned damage[] = {0x20000, 0x40010, 0x5ffff, 0x80000, 0x88000, 0xa0000, END-1};
        for (unsigned i = 0; i < sizeof damage / sizeof *damage; ++i) {
            reset(true, false);
            flash[raw_offset(damage[i])] ^= 1;
            nrio_install_region("replay", &info, snapshot_buffer, true, true);
            flash[raw_offset(damage[i])] ^= 1;
            assert(!backup_ready && !erases && !memcmp(flash, before, STORAGE));
        }
        reset(false, false);
        nrio_install_region("replay", &info, snapshot_buffer, true, true);
        assert(backup_ready && !erases && !memcmp(flash, before, STORAGE));
        const unsigned changes[] = {0xa0000, 0x40010, 0x20000, 0x8008};
        for (unsigned i = 0; i < sizeof changes / sizeof *changes; i++) {
            reset(true, false);
            change_after_confirm = raw_offset(changes[i]);
            nrio_install_region("replay", &info, snapshot_buffer, true, true);
            assert(backup_ready && !change_after_confirm && !erases);
        }
        reset(true, false);
        unsigned session = next_region("replay");
        nrio_install_region("replay", &info, snapshot_buffer, true, true);
        check_region_backup("replay", session, &info, before, false);
        assert(backup_ready && erases);
        assert(!memcmp(flash, before, raw_offset(0x40000)));
        assert(!memcmp(flash + raw_offset(0x60000), before + raw_offset(0x60000),
                       raw_offset(0x80000) - raw_offset(0x60000)));
        assert(nrio_inspect_boot(0x40000, info.sectors).kind == NRIO_BOOT_UDISK);
        assert(nrio_recovery_read(0x80000 / SECTOR_SIZE, sizeof stock / SECTOR_SIZE, main_dump));
        assert(!memcmp(main_dump, stock, sizeof stock));
        assert(nrio_setup_target_for(&info)==NRIO_SETUP_FORMAT);
        unsigned previous = erases;
        backup_ready = false;
        nrio_install_region("replay", &info, snapshot_buffer, true, true);
        assert(!backup_ready && erases == previous);
    }
    puts("PASS XuluDisk stock installer safeguards on both geometries");
    return 0;
}

/* Positive control for the refusal test. An erased stock area with a
   known primary route should reach confirmation and support repair. */
static int check_stock_repair(const char *safe, const char *payload)
{
    load_fixture(payload, stock, sizeof(stock));
    memset(main_dump, 0xff, sizeof(main_dump));
    map_fixture(safe, 0x8000, 0x20000, 0x20000);
    memset(before, 0xff, sizeof(before));
    for (unsigned i = 0; i < MAX_PAGES; ++i)
        memcpy(before + i * PAGE_RECORD_SIZE, main_dump + i * PAGE_SIZE, PAGE_SIZE);
    for (pages = 64; pages <= 128; pages *= 2) {
        const struct nrio_raw_info info = {0x40000, pages * PAGE_RECORD_SIZE, 0x2555d5ec};
        reset(false, false);
        nrio_install_region("stock", &info, snapshot_buffer, true, false);
        assert(backup_ready && !erases && !memcmp(flash, before, STORAGE));
        reset(true, false);
        snprintf(damage_file, sizeof damage_file, "stock/region-%03u/blocks.bin",
                 next_region("stock"));
        nrio_install_region("stock", &info, snapshot_buffer, true, false);
        assert(backup_ready && !damage_file[0] && !erases && !memcmp(flash, before, STORAGE));
        reset(true, true);
        nrio_install_region("stock", &info, snapshot_buffer, true, false);
        assert(erases == 1 && erase_order[0] == 0x80000 && error.stage == NRIO_RAW_WRITE_VERIFY_DATA);
        assert(NRIO_RAW_SNAPSHOT_OFFSET(error.detail) == 0);
        assert((NRIO_RAW_SNAPSHOT_SAVED(error.detail) ^ NRIO_RAW_SNAPSHOT_LIVE(error.detail)) == 1);
        reset(true, false);
        nrio_install_region("stock", &info, snapshot_buffer, true, false);
        // Already-erased payload blocks can be skipped. Publish the map last.
        assert(erases >= 2 && erase_order[erases-1] == 0x40000);
        for (unsigned i = 0; i + 1 < erases; ++i)
            assert(erase_order[i] >= 0x80000 && erase_order[i] < END);
        assert(!memcmp(flash, before, 0x40000 / PAGE_SIZE * PAGE_RECORD_SIZE));
        assert(nrio_inspect_boot(0x40000, info.sectors).kind == NRIO_BOOT_UDISK);
        assert(nrio_recovery_read(0x80000 / SECTOR_SIZE, sizeof(stock)/SECTOR_SIZE, main_dump));
        assert(!memcmp(main_dump, stock, sizeof(stock)));
    }
    puts("PASS stock repair, cancellation, damaged backup and first block verification failure on both geometries");
    return 0;
}

static void session_text(unsigned session, char *out, size_t capacity)
{
    char path[96];
    snprintf(path, sizeof path, "manager/region-%03u/SESSION.TXT", session);
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t n = fread(out, 1, capacity-1, f);
    assert(feof(f) && !ferror(f) && !fclose(f));
    out[n] = 0;
}

// Exercise each changed payload block in both directions. The target can
// contain entirely erased pages which the writer correctly skips.
static void check_write_faults(const struct nrio_raw_info *info, const uint8_t *original,
                               const uint8_t *target, bool returning)
{
    uint8_t erased[PAGE_RECORD_SIZE];
    memset(erased,0xff,sizeof erased);
    unsigned cases=0, blocks=sizeof stock / (pages * PAGE_SIZE);
    const unsigned stages[]={NRIO_RAW_WRITE_ERASE, NRIO_RAW_WRITE_PROGRAM,
                             NRIO_RAW_WRITE_VERIFY_READ, NRIO_RAW_WRITE_VERIFY_DATA};
    for (unsigned block=0;block<blocks;++block) {
        unsigned base=payload_address(block,!returning)/PAGE_SIZE;
        for (unsigned i=0;i<sizeof stages/sizeof *stages;++i) {
            reset(true,false);
            memcpy(flash,original,STORAGE);
            failed_stage=stages[i];
            failed_page=base;
            if (failed_stage==NRIO_RAW_WRITE_PROGRAM) {
                // Fail the last page that would actually be programmed.
                unsigned end=base+pages;
                while (end>base && !memcmp(target+(end-1)*PAGE_RECORD_SIZE,
                                           erased,
                                           PAGE_RECORD_SIZE)) --end;
                if (end==base) continue;
                failed_page=end-1;
            } else if (failed_stage!=NRIO_RAW_WRITE_ERASE) failed_page+=pages-1;
            unsigned id=next_region("manager");
            if (returning) nrio_install_region("manager",info,snapshot_buffer,true,true);
            else nrio_manage_xuludisk("manager",info,snapshot_buffer,false);
            assert(backup_ready && erases==block+1 && error.stage==failed_stage && error.page==failed_page);
            assert(!memcmp(original,flash,raw_offset(0x80000)));
            for (unsigned j=0;j<blocks;++j) {
                unsigned address=payload_address(j,!returning);
                if (j<=block) assert(erase_order[j]==address);
                if (j==block) continue;
                unsigned offset=raw_offset(address);
                const uint8_t *expected=j<block ? target : original;
                assert(!memcmp(expected+offset,flash+offset,pages*PAGE_RECORD_SIZE));
            }
            check_region_backup("manager",id,info,original,!returning);
            char log[4096], progress[96];
            session_text(id,log,sizeof log);
            if (failed_stage == NRIO_RAW_WRITE_VERIFY_DATA) {
                assert(NRIO_RAW_SNAPSHOT_OFFSET(error.detail) == PAGE_RECORD_SIZE - 1);
                assert(strstr(log, "Spare byte +0x3F") && strstr(log, "Expected "));
            }
            snprintf(progress,sizeof progress,"Blocks verified: %u/%u. Last attempted block: 0x%08X.",
                     block,blocks+1,base*PAGE_SIZE);
            assert(strstr(log,progress) && strstr(log,"NAND may be partly updated.") &&
                   !strstr(log,"All rewritten blocks verified."));
            ++cases;
        }
    }
    printf("PASS %u pages: %u %s write failures, backups and session records\n",
           pages,cases,returning?"stock":"install");
}

static void check_interruptions(const struct nrio_raw_info *info, const uint8_t *original,
                                const uint8_t *target, bool returning)
{
    unsigned count = 0, blocks = sizeof stock / (pages * PAGE_SIZE);
    for (unsigned block = 0; block <= blocks; ++block) {
        for (enum cut_point point = AFTER_ERASE; point <= BEFORE_FINAL; ++point) {
            if ((block == blocks) != (point == BEFORE_FINAL)) continue;
            unsigned address = block == blocks ? 0x40000 : payload_address(block,!returning);
            if (point == DURING_PROGRAM) {
                unsigned i = 0, bytes = pages * PAGE_RECORD_SIZE;
                while (i < bytes && target[raw_offset(address)+i] == 0xff) ++i;
                if (i == bytes) continue;
            }
            unsigned id = next_region("manager");
            assert(!fflush(NULL));
            pid_t pid = fork();
            assert(pid >= 0);
            if (!pid) {
                reset(true,false);
                memcpy(flash,original,STORAGE);
                cut_original = original;
                cut_block = block;
                cut = point;
                if (returning) nrio_install_region("manager",info,snapshot_buffer,true,true);
                else nrio_manage_xuludisk("manager",info,snapshot_buffer,false);
                _exit(1);
            }
            int status;
            assert(waitpid(pid,&status,0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 73);
            check_region_backup("manager",id,info,original,!returning);
            char log[4096], last[48];
            session_text(id,log,sizeof log);
            snprintf(last,sizeof last,"0x%08X%s",address,point == BEFORE_FINAL ? " verified.\n" : ".\n");
            size_t n = strlen(log), suffix = strlen(last);
            assert(n >= suffix && !strcmp(log+n-suffix,last));
            assert(!strstr(log,"All rewritten blocks verified."));
            printf("CUT manager/region-%03u %u %u\n",id,point == BEFORE_FINAL ? blocks+1 : block,blocks+1);
            ++count;
        }
    }
    printf("PASS %u pages: %u abrupt stops during %s, original backups intact\n",
           pages,count,returning?"stock return":"installation");
}

static int check_disk_manager(const char *safe, const char *disk, const char *payload, const char *prior)
{
    identify_fixture(disk);
    load_fixture(payload, stock, sizeof stock);
    memset(main_dump, 0xff, sizeof main_dump);
    map_fixture(safe, 0x8000, 0x20000, 0x20000);
    uint32_t slots[UDISK_ALLOCATION_COUNT];
    for (unsigned i=0; i<UDISK_ALLOCATION_COUNT; ++i)
        slots[i] = i<6 ? 0x80000 + i*UDISK_ALLOCATION_BYTES : UINT32_MAX;
    udisk_build_secondary_chunk(slots, main_dump + 0x40000);
    memcpy(main_dump + 0x80000, stock, sizeof stock);
    memset(before, 0xff, sizeof before);
    for (unsigned i=0; i<MAX_PAGES; ++i)
        memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
    assert(!mkdir("manager",0700));
    const char *candidate = "manager/XuluDisk.nds";
    copy_image(disk,candidate);
    for (pages=64; pages<=128; pages*=2) {
        const struct nrio_raw_info info = {0x400000,pages*PAGE_RECORD_SIZE,0x2555d5ec};
        if (prior) {
            // Replay an actual previous release, including the erased tail.
            reset(true,false);
            memset(main_dump,0xff,sizeof stock);
            FILE *old=fopen(prior,"rb");
            assert(old);
            size_t bytes=fread(main_dump,1,sizeof stock,old);
            assert(feof(old) && !ferror(old) && !fclose(old));
            uint32_t crc=nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX;
            assert((bytes==0xa5040 && crc==NRIO_XULUDISK_PREVIOUS_CRC) ||
                   (bytes==0xa4a40 && (crc==0xf1d2e5fb || crc==0xd291c7d4)) ||
                   (bytes==0xa2840 && crc==0x41c2b72b) ||
                   (bytes==0xa2640 && (crc==0x5d012065 || crc==0x740225e4 || crc==0xa1a0e327 || crc==0xcc197be6)) ||
                   (bytes==0xa2440 && crc==0x43b78eae) ||
                   (bytes==0xa1840 && crc==0xdc59f0c4));
            for (unsigned i=0;i<sizeof stock/PAGE_SIZE;++i)
                memcpy(flash+raw_offset(0x80000+i*PAGE_SIZE),main_dump+i*PAGE_SIZE,PAGE_SIZE);
            static uint8_t previous[STORAGE];
            memcpy(previous,flash,STORAGE);
            unsigned session=next_region("manager");
            copy_image(prior,candidate);
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(!backup_ready && !erases && next_region("manager")==session);
            copy_image(disk,candidate);
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,true);
            assert(!backup_ready && !erases && next_region("manager")==session);
            assert(!memcmp(flash,previous,STORAGE));
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(backup_ready && erases && !memcmp(flash,previous,raw_offset(0x80000)));
            check_region_backup("manager",session,&info,previous,false);
            char log[4096];
            session_text(session,log,sizeof log);
            assert(strstr(log,"All rewritten blocks verified."));
            assert(nrio_recovery_read(0x80000/SECTOR_SIZE,sizeof stock/SECTOR_SIZE,main_dump));
            static uint8_t expected[sizeof stock];
            memset(expected,0xff,sizeof expected);
            load_fixture(disk,expected,fixture_disk_size);
            assert(!memcmp(main_dump,expected,sizeof stock));
            unsigned written=erases;
            backup_ready=false;
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(!backup_ready && erases==written && next_region("manager")==session+1);
            printf("PASS %u pages: previous release to current, backups, no repeat write\n",pages);
            continue;
        }
        unsigned id = next_region("manager");
        reset(true,false);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,true);
        assert(!backup_ready && !erases && next_region("manager")==id && !memcmp(before,flash,STORAGE));
        FILE *f = fopen(candidate,"r+b");
        assert(f && !fseek(f,-1,SEEK_END));
        int last = fgetc(f);
        assert(last!=EOF && !fseek(f,-1,SEEK_END) && fputc(last^1,f)!=EOF && !fclose(f));
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(!backup_ready && !erases && next_region("manager")==id);
        copy_image(disk,candidate);
        for (unsigned i=0; i<2; ++i) {
            reset(true,false);
            flash[raw_offset(i?0x40004:0x90000)] ^= 1;
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(!backup_ready && !erases && next_region("manager")==id);
        }
        reset(false,false);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
        // Include every allocation, the final partial sector and changes
        // that leave the original open file handle readable.
        for (unsigned i=0; i<11; ++i) {
            reset(true,false);
            strcpy(damage_file,candidate);
            fault_chunk = i;
            fault = i<6 ? FLIP_CHUNK : i==6 ? FLIP_LAST : i==7 ? REMOVE_FILE :
                    i==8 ? REPLACE_FILE : i==9 ? APPEND_BYTE : SHORTEN_FILE;
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(backup_ready && !damage_file[0] && !erases);
            assert(!memcmp(before,flash,STORAGE));
            copy_image(disk,candidate);
        }
        printf("PASS %u pages: all 11 file changes stopped before erase\n",pages);
        reset(true,false);
        change_after_confirm = raw_offset(0x8008);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(backup_ready && !change_after_confirm && !erases);
        reset(true,false);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(backup_ready && erases && !memcmp(before,flash,raw_offset(0x40000)));
        static uint8_t installed[STORAGE];
        memcpy(installed,flash,STORAGE);
        unsigned count=erases;
        id=next_region("manager");
        backup_ready=false;
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(!backup_ready && erases==count && next_region("manager")==id);
        erases=0;
        nrio_install_region("manager",&info,snapshot_buffer,true,true);
        assert(backup_ready && erases && !memcmp(before,flash,raw_offset(0x40000)));
        assert(nrio_recovery_read(0x80000/SECTOR_SIZE,sizeof stock/SECTOR_SIZE,main_dump));
        assert(!memcmp(main_dump,stock,sizeof stock));
        check_interruptions(&info,before,installed,false);
        check_interruptions(&info,installed,before,true);
        check_write_faults(&info,before,installed,false);
        check_write_faults(&info,installed,before,true);
        for (unsigned trial=0; trial<4; ++trial) {
            bool returning=trial%2;
            reset(true,false);
            if (returning) memcpy(flash,installed,STORAGE);
            fail_final_lba=trial<2 ? END / SECTOR_SIZE - 1 : 0x80000 / SECTOR_SIZE;
            id=next_region("manager");
            if (returning) nrio_install_region("manager",&info,snapshot_buffer,true,true);
            else nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(!fail_final_lba && erases && !memcmp(flash,returning?before:installed,STORAGE));
            char log[4096];
            session_text(id,log,sizeof log);
            assert(strstr(log,"Final verification failed") && !strstr(log,"All rewritten blocks verified."));
            assert(strstr(log,"Verified backup file:"));
            check_region_backup("manager",id,&info,returning?installed:before,!returning);
        }
        reset(true,false);
        id=next_region("manager");
        snprintf(damage_file,sizeof damage_file,"manager/region-%03u/blocks.bin",id);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(backup_ready && !damage_file[0] && !erases && !memcmp(flash,before,STORAGE));
        char log[4096];
        session_text(id,log,sizeof log);
        assert(strstr(log,"Backup not verified:") && !strstr(log,"Verified backup file:"));
        assert(!strstr(log,"Last attempted block:"));
    }
    if (prior) return 0;
    puts("PASS XuluDisk Manager review, corruption, cancel, install, repeat and return to stock");
    return 0;
}

static int sunny_review_replay(const char *dump)
{
    const struct nrio_raw_info info = {0x200000, NRIO_RAW_WORKSPACE_BYTES, 0x2514d3ec};
    pages = 128;
    load_fixture(dump, main_dump, END);
    memset(before, 0xff, sizeof before);
    for (unsigned i = 0; i < MAX_PAGES; ++i)
        memcpy(before + i * PAGE_RECORD_SIZE, main_dump + i * PAGE_SIZE, PAGE_SIZE);
    const unsigned changes[] = {0, 0x801c, 0x20200, 0x5fff8, 0x98000, 0x13ffff};
    for (unsigned i = 0; i < sizeof changes / sizeof *changes; ++i) {
        unsigned offset = changes[i] / PAGE_SIZE * PAGE_RECORD_SIZE + changes[i] % PAGE_SIZE;
        if (i) before[offset] ^= 1;
        reset(true, false);
        nrio_manage_xuludisk("sunny", &info, snapshot_buffer, true);
        nrio_manage_xuludisk("sunny", &info, snapshot_buffer, false);
        nrio_install_region("sunny", &info, snapshot_buffer, false, false);
        assert(!backup_ready && !erases && !memcmp(before, flash, STORAGE));
        if (i) before[offset] ^= 1;
    }
    return 0;
}

static void check_sunny_backup(unsigned id, const struct nrio_raw_info *info)
{
    char path[96];
    snprintf(path,sizeof path,"manager/region-%03u/blocks.bin",id);
    FILE *f=fopen(path,"rb");
    uint8_t tag[12];
    assert(f && fread(tag,1,12,f)==12 && !memcmp(tag,"NRIOREG1",8) && word(tag+8)==3);
    for (unsigned i=0;i<3;++i) {
        unsigned at=0x80000+(i+1)%3*0x40000;
        uint32_t h[4];
        assert(fread(h,1,sizeof h,f)==sizeof h);
        assert(h[0]==at/512 && h[1]==info->nand_id && h[2]==sizeof workspace);
        assert(fread(workspace,1,sizeof workspace,f)==sizeof workspace);
        assert(!memcmp(workspace,before+raw_offset(at),sizeof workspace));
        assert(h[3]==nrio_update_crc32(UINT32_MAX,workspace,sizeof workspace));
    }
    assert(fgetc(f)==EOF && !ferror(f) && !fclose(f));
}

// Local captures only. Unavailable firmware spare bytes are simulated
// using the pre-write records. No cartridge or SD driver is linked.
static void compact_safe_replay(const struct nrio_raw_info *info)
{
    static uint8_t saved[STORAGE], image[0x20000];
    memcpy(saved,flash,sizeof saved);
    mkdir("compact",0700);
    copy_image("replacement.nds","compact/safe-replacement.nds");
    load_fixture("replacement.nds",image,512);
    const unsigned used=word(image+0x80);
    assert(used && used<=0x18000);
    load_fixture("replacement.nds",image,used);
    // A recognized patch may carry the pre-relocation CRC. The installer
    // must leave the input file alone and publish the corrected header.
    static uint8_t input[0x20000];
    memcpy(input,image,used);
    unsigned header_crc=nrio_safe_mode_crc16(image,0x15e);
    image[0x15e]=header_crc;
    image[0x15f]=header_crc>>8;
    const unsigned corrupt[]={0x15e,0x10,0x34,0x80,word(image+0x30)};
    for (unsigned i=0; i<sizeof corrupt/sizeof *corrupt; ++i) {
        // A correct header does not checksum the ARM7 binary. Exercise
        // this rejection specifically with the stale-CRC fixture.
        if (i==4 && !memcmp(input,image,512)) continue;
        assert(corrupt[i]<used);
        input[corrupt[i]]^=1;
        FILE *bad=fopen("compact/safe-replacement.nds","wb");
        assert(bad && fwrite(input,1,used,bad)==used && !fclose(bad));
        input[corrupt[i]]^=1;
        reset(true,false);
        memcpy(flash,saved,sizeof saved);
        nrio_install_region("compact",info,snapshot_buffer,false,false);
        assert(!backup_ready && !erases && !memcmp(flash,saved,sizeof saved));
    }
    // A valid header declaring one byte beyond the six live chunks.
    uint8_t oversized[0x18001];
    memset(oversized,255,sizeof oversized);
    memcpy(oversized,image,used);
    oversized[0x80]=1; oversized[0x81]=0x80; oversized[0x82]=1; oversized[0x83]=0;
    unsigned crc=nrio_safe_mode_crc16(oversized,0x15e);
    oversized[0x15e]=crc; oversized[0x15f]=crc>>8;
    FILE *big=fopen("compact/safe-replacement.nds","wb");
    assert(big && fwrite(oversized,1,sizeof oversized,big)==sizeof oversized && !fclose(big));
    reset(true,false);
    memcpy(flash,saved,sizeof saved);
    nrio_install_region("compact",info,snapshot_buffer,false,false);
    assert(!backup_ready && !erases);
    copy_image("replacement.nds","compact/safe-replacement.nds");
    for (unsigned t=0; t<7; ++t) {
        reset(t!=0,false);
        memcpy(flash,saved,sizeof saved);
        if (t==1) change_after_confirm=raw_offset(0x40000);
        if (t==2) change_after_confirm=raw_offset(0x8004);
        if (t==3) memcpy(flash+raw_offset(0x40004),flash+raw_offset(0x8000),4);
        if (t==4) memcpy(flash+raw_offset(0x8004),flash+raw_offset(0x8000),4);
        if (t==5) snprintf(damage_file,sizeof damage_file,"compact/region-%03u/blocks.bin",next_region("compact"));
        nrio_install_region("compact",info,snapshot_buffer,false,false);
        assert(!change_after_confirm && !damage_file[0]);
        if (t<6) {
            assert(!erases && backup_ready==(t!=3 && t!=4));
            continue;
        }
        assert(backup_ready && erases==1 && erase_order[0]==(pages==128?0:0x20000));
        assert(!memcmp(saved,flash,raw_offset(0x20000)));
        assert(!memcmp(saved+raw_offset(0x40000),flash+raw_offset(0x40000),STORAGE-raw_offset(0x40000)));
        for (unsigned offset=0;offset<used;offset+=512) {
            unsigned addr=word(saved+raw_offset(0x8000+4*(offset/0x4000)))+offset%0x4000;
            assert(nrio_recovery_read(addr/512,1,main_dump+offset));
        }
        assert(!memcmp(main_dump,image,used));
    }
    load_fixture("compact/safe-replacement.nds",main_dump,used);
    assert(!memcmp(input,main_dump,used));
    if (memcmp(input,image,512)) puts("PASS stale relocation CRC corrected in RAM, original SD image preserved");
    memcpy(flash,saved,sizeof saved);
    erases=0;
    puts("PASS compact safe replacement, cancellation, changed maps, overlap, backup, preserved firmware");
}

// Replay an ordinary update with an independent compact primary. No
// captured model/geometry pair or boot-block checksum is supplied.
static void compact_disk_replay(const struct nrio_raw_info *info)
{
    static uint8_t saved[STORAGE];
    memcpy(saved,flash,sizeof saved);
    struct nrio_boot_rom boot=nrio_inspect_primary_route(info->sectors);
    struct nrio_safe_mode_identity identity;
    assert(nrio_safe_mode_identity(info->sectors,&boot,&identity));
    for (unsigned i=0; i<5; ++i) {
        reset(true,false);
        memcpy(flash,saved,sizeof saved);
        // This inactive byte makes the complete table differ from the archive.
        flash[raw_offset(0x41234)]^=1;
        if (i==0) change_after_confirm=raw_offset(0x20240);
        if (i==1) change_after_confirm=raw_offset(0x41235);
        if (i==2) flash[raw_offset(0x40000+72*4)]^=1;
        if (i==3) memcpy(flash+raw_offset(0x8004),flash+raw_offset(0x8000),4);
        nrio_manage_xuludisk("manager",info,snapshot_buffer,false);
        assert(!change_after_confirm);
        if (i<4) {
            assert(!erases && backup_ready==(i<2));
            continue;
        }
        assert(backup_ready && erases==sizeof stock/(pages*PAGE_SIZE));
        assert(erase_order[erases-1]==0x80000);
        assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
        assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
        for (unsigned page=0;page<sizeof stock/PAGE_SIZE;++page)
            memcpy(stock+page*PAGE_SIZE,saved+raw_offset(0x80000+page*PAGE_SIZE),PAGE_SIZE);
        erases=0; backup_ready=false;
        change_after_confirm=raw_offset(0x41235);
        nrio_install_region("manager",info,snapshot_buffer,true,true);
        assert(backup_ready && !change_after_confirm && !erases);
        flash[raw_offset(0x41235)]^=1;
        backup_ready=false;
        nrio_install_region("manager",info,snapshot_buffer,true,true);
        assert(backup_ready && erases==sizeof stock/(pages*PAGE_SIZE));
        assert(erase_order[erases-1]==0x80000);
        flash[raw_offset(0x41234)]^=1;
        assert(!memcmp(flash,saved,raw_offset(0x80000)));
        assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
        assert(!memcmp(main_dump,stock,sizeof stock));
    }
    memcpy(flash,saved,sizeof saved);
    puts("PASS compact primary, extended map, late mutations, duplicate and displaced entries");
}

static int sunny_recovery_replay(const char *sample, const char *disk)
{
    identify_fixture(disk);
    struct nrio_raw_info info = {0x200000, NRIO_RAW_WORKSPACE_BYTES, 0x2514d3ec};
    pages = 128;
    load_fixture(sample, main_dump, END);
    load_fixture("spare", workspace, pages * SPARE_SIZE);
    for (unsigned i = 0; i < pages; ++i) {
        memcpy(before + i * PAGE_RECORD_SIZE, main_dump + i * PAGE_SIZE, PAGE_SIZE);
        memcpy(before + i * PAGE_RECORD_SIZE + PAGE_SIZE, workspace + i * SPARE_SIZE, SPARE_SIZE);
    }
    const char *backup = "blocks.bin"; // Host fixture only, outside the simulated SD.
    FILE *f = fopen(backup, "rb");
    assert(f && !fseek(f,12,SEEK_SET));
    for (unsigned i=0; i<4; ++i) {
        uint32_t h[4];
        assert(fread(h,1,sizeof h,f)==sizeof h && h[2]==sizeof workspace);
        assert(h[0]==(i==3?0x40000:0x80000+i*0x40000)/512);
        assert(fread(before+raw_offset(h[0]*512),1,h[2],f)==h[2]);
    }
    assert(!fclose(f));
    for (unsigned i=0; i<MAX_PAGES; ++i)
        memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
    const char *candidate="manager/XuluDisk.nds";
    copy_image(disk,candidate);
    reset(true,false);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,true);
    assert(!backup_ready && !erases && !next_region("manager") && !memcmp(before,flash,STORAGE));

    const unsigned changed[]={0x8000,0x20000,0x40000,0x5fff8,0x80000,0x98000,0xc0000,0x13ffff};
    for (unsigned i=0;i<sizeof changed/sizeof changed[0];++i) {
        reset(true,false);
        flash[raw_offset(changed[i])] ^= 1;
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(!backup_ready && !erases);
    }
    // Same verified boot layout, different supported NAND manufacturer.
    assert(!mkdir("alternate",0777));
    copy_image(disk,"alternate/XuluDisk.nds");
    reset(true,false);
    info.nand_id=0x2514d3ad;
    nrio_manage_xuludisk("alternate",&info,snapshot_buffer,false);
    assert(backup_ready && erases==3 && !memcmp(before,flash,raw_offset(0x80000)));
    puts("PASS Sunny Flash layout on alternate NAND, boot blocks preserved");
    info.nand_id=0x2514d3ec;
    reset(true,false);
    ++info.nand_id;
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(!backup_ready && !erases);
    --info.nand_id;
    reset(false,false);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
    reset(true,false);
    snprintf(damage_file,sizeof damage_file,"manager/region-%03u/blocks.bin",next_region("manager"));
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && !damage_file[0] && !erases);
    reset(true,false);
    change_after_confirm=raw_offset(0x40000);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && !change_after_confirm && !erases);
    reset(true,false);
    snprintf(damage_file,sizeof damage_file,"%s",candidate);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && !damage_file[0] && !erases);
    copy_image(disk,candidate);
    // The SD starts without any stock backup. Only the firmware is bundled.
    const char *built_in="nitro:/XuluDisk-063.nds";
    assert(!mkdir("nitro:",0700));
    copy_image(disk,built_in);
    assert(!truncate(candidate,512));
    reset(false,false);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,true);
    assert(!backup_ready && !erases);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
    reset(true,false);
    snprintf(damage_file,sizeof damage_file,"%s",built_in);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && !damage_file[0] && !erases);
    reset(true,false);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(!backup_ready && !erases);
    copy_image(disk,built_in);
    assert(!unlink(candidate));
    reset(true,false);
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && erases==3 && !memcmp(flash,before,raw_offset(0x80000)));
    memset(stock,255,sizeof stock);
    load_fixture(disk,stock,fixture_disk_size);
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert(!memcmp(main_dump,stock,sizeof stock));
    assert(!unlink(built_in));
    copy_image(disk,candidate);
    puts("PASS standalone firmware, no original backup, fresh backup and late changes");
    // A failed write must not fall through to the next block or publish
    // a successful log. Include the original stage-6 failure at page 130h.
    const unsigned stages[]={NRIO_RAW_WRITE_ERASE, NRIO_RAW_WRITE_PROGRAM,
                             NRIO_RAW_WRITE_VERIFY_READ, NRIO_RAW_WRITE_VERIFY_DATA};
    for (unsigned i=0;i<3;++i) {
        unsigned at=0x80000+(i+1)%3*0x40000;
        for (unsigned k=0;k<4;++k) {
            reset(true,false);
            failed_stage=stages[k];
            failed_page=at/PAGE_SIZE+(k==3?48:0);
            unsigned trial=next_region("manager");
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            assert(backup_ready && erases==i+1 && error.stage==failed_stage && error.page==failed_page);
            assert(!memcmp(before,flash,raw_offset(0x80000)));
            if (i<2) assert(!memcmp(before+raw_offset(0x80000),flash+raw_offset(0x80000),sizeof workspace));
            char failure[4096];
            session_text(trial,failure,sizeof failure);
            assert(!strstr(failure,"All rewritten blocks verified.") && strstr(failure,"Verified backup file:"));
        }
    }
    puts("PASS 12 Sunny erase, program, readback and mismatch failures");
    for (unsigned stop=0;stop<7;++stop) {
        unsigned trial=next_region("manager");
        assert(!fflush(NULL));
        pid_t pid=fork();
        assert(pid>=0);
        if (!pid) {
            reset(true,false);
            cut_original=before;
            cut_block=stop/2;
            cut=stop==6 ? BEFORE_FINAL : stop%2 ? DURING_PROGRAM : AFTER_ERASE;
            nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
            _exit(1);
        }
        int status;
        assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==73);
        check_sunny_backup(trial,&info);
        char interrupted[4096];
        session_text(trial,interrupted,sizeof interrupted);
        assert(!strstr(interrupted,"All rewritten blocks verified."));
    }
    puts("PASS 7 Sunny interruptions, complete fresh backup before every erase");
    reset(true,false);
    unsigned id=next_region("manager");
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(backup_ready && erases==3 && !memcmp(before,flash,raw_offset(0x80000)));
    char log[4096];
    session_text(id,log,sizeof log);
    assert(strstr(log,"All rewritten blocks verified."));
    check_sunny_backup(id,&info);
    assert(erase_order[0]==0xc0000 && erase_order[1]==0x100000 && erase_order[2]==0x80000);
    memset(stock,255,sizeof stock);
    load_fixture(disk,stock,fixture_disk_size);
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert(!memcmp(main_dump,stock,sizeof stock));
    erases=0;
    backup_ready=false;
    nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
    assert(!erases && !backup_ready && next_region("manager")==id+1);
    nrio_install_region("manager",&info,snapshot_buffer,false,false);
    assert(!erases && !backup_ready && next_region("manager")==id+1);
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert(!memcmp(main_dump,stock,sizeof stock));
    compact_safe_replay(&info);
    puts("PASS Sunny Flash exact interrupted image, late changes, backup, payload only, repeat");
    // Rehearse the raw restore primitive against the original stock archive,
    // not the new backup of the interrupted state. No production restore UI.
    f=fopen(backup,"rb");
    assert(f && !fseek(f,12,SEEK_SET));
    backup_ready=true;
    for (unsigned i=0; i<3; ++i) {
        uint32_t h[4];
        assert(fread(h,1,sizeof h,f)==sizeof h && h[2]==sizeof workspace);
        assert(fread(workspace,1,h[2],f)==h[2]);
        uint8_t *live=flash+raw_offset(h[0]*512);
        uint32_t crc=nrio_update_crc32(UINT32_MAX,live,h[2]);
        assert(nrio_recovery_restore_session_block(h[0],workspace,crc));
        assert(!memcmp(live,workspace,h[2]));
    }
    assert(!fclose(f) && !memcmp(before,flash,raw_offset(0x80000)));
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==0x3dbef02e);
    puts("PASS simulated stock restore from original region-004 including spare bytes");
    compact_safe_replay(&info);
    compact_disk_replay(&info);
    pages=64;
    info.workspace_bytes=pages*PAGE_RECORD_SIZE;
    info.nand_id=0x12345678;
    // Unknown cart, out-of-order second and third 16 KiB allocations.
    for (unsigned i=0;i<4;++i) {
        uint8_t *a=flash+raw_offset(0x8004+i), *b=flash+raw_offset(0x8008+i);
        uint8_t tmp=*a; *a=*b; *b=tmp;
    }
    for (unsigned i=0;i<8*PAGE_RECORD_SIZE;++i) {
        uint8_t *a=flash+raw_offset(0x24000)+i, *b=flash+raw_offset(0x28000)+i;
        uint8_t tmp=*a; *a=*b; *b=tmp;
    }
    compact_safe_replay(&info);
    compact_disk_replay(&info);
    return 0;
}

// Brand-independent table checks. Keep the archived secondary map and
// payload intact while exercising a separately verified primary route.
static int check_map_variants(const char *safe, const char *disk, const char *fire16, const char *fire8)
{
    identify_fixture(disk);
    assert(!mkdir("variants",0700));
    copy_image(disk,"variants/XuluDisk.nds");
    load_fixture(fire16,main_dump,END);
    assert((nrio_update_crc32(UINT32_MAX,main_dump+0x80000,sizeof stock)^UINT32_MAX)==0x8502974b);
    assert(main_dump[0x13fffc]!=0xff);
    main_dump[0x13fffc]=0xff;
    memcpy(stock,main_dump+0x80000,sizeof stock);
    assert((nrio_update_crc32(UINT32_MAX,stock,sizeof stock)^UINT32_MAX)==0x3dbef02e);
    for (pages=64;pages<=128;pages*=2) {
        const struct nrio_raw_info info={0x400000,pages*PAGE_RECORD_SIZE,0x2555d5ec};
        for (unsigned scenario=0;scenario<12;++scenario) {
            load_fixture(scenario==1 || scenario==3 ? fire8 : fire16, main_dump, END);
            memset(main_dump,0xff,0x40000);
            map_fixture(safe,0x8000,0x20000,0x20000);
            if (scenario!=0 && scenario!=3 && scenario!=10) memcpy(main_dump+0x80000,stock,sizeof stock);
            if (scenario==11) main_dump[0x5fff8]=2;
            if (scenario==10) main_dump[0x41234]^=1;
            if (scenario==2 || scenario==6) main_dump[0x41234]^=1; // unused bytes after terminator
            if (scenario==4) main_dump[0x40000+47*4]^=1;
            if (scenario==5) main_dump[0x40000+48*4]^=1;
            if (scenario==7) main_dump[0x5fffc]^=1;
            if (scenario==8) main_dump[0x8000]^=1;
            if (scenario==9) main_dump[0x13fffc]^=3;
            memset(before,255,sizeof before);
            for (unsigned i=0;i<MAX_PAGES;++i)
                memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
            reset(true,false);
            unsigned id=next_region("variants");
            nrio_manage_xuludisk("variants",&info,snapshot_buffer,true);
            assert(!backup_ready && !erases && next_region("variants")==id && !memcmp(before,flash,STORAGE));
            if (scenario==6) change_after_confirm=raw_offset(0x41235);
            nrio_manage_xuludisk("variants",&info,snapshot_buffer,false);
            if (scenario==6) {
                assert(backup_ready && !change_after_confirm && !erases);
            } else if (scenario>=3 && scenario<10) {
                assert(!backup_ready && !erases && next_region("variants")==id && !memcmp(before,flash,STORAGE));
            } else {
                unsigned blocks=sizeof stock/(pages*PAGE_SIZE);
                assert(backup_ready && erases>=blocks && !memcmp(before,flash,raw_offset(0x80000)));
                if (scenario!=0) assert(erases==blocks && erase_order[blocks-1]==0x80000);
                assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
                assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
                backup_ready=false;
                unsigned prior=erases;
                nrio_manage_xuludisk("variants",&info,snapshot_buffer,false);
                assert(!backup_ready && erases==prior && next_region("variants")==id+1);
            }
        }
    }
    puts("PASS 24 map cases including Fire16 padding, extended table, inactive bytes, corruption and late changes");
    return 0;
}

// A main-area capture has no spare data. Use erased spares and simulate
// the independent live FTL check. The original dump is read-only.
static bool read_short_sector(void *unused, uint32_t sector, uint8_t *data)
{
    (void)unused;
    return nrio_recovery_read(sector,1,data);
}
static int short_menu(const char *capture,const char *disk,const char *payload, const char *safe)
{
    identify_fixture(disk);
    pages=capture ? 128 : 64;
    const struct nrio_raw_info info={0x400000,pages*PAGE_RECORD_SIZE,0x2555d5ec};
    load_fixture(payload,stock,sizeof stock);
    unsigned marker = 0x59d8b;
    if (capture) {
        load_fixture(capture,main_dump,END);
    } else {
        // A different header, marker across a sector boundary and dirty
        // expansion space. No private backup is needed for this regression.
        memset(main_dump,255,END);
        map_fixture(safe,0x8000,0x20000,0x20000);
        uint32_t slots[UDISK_ALLOCATION_COUNT];
        for (unsigned i=0;i<UDISK_ALLOCATION_COUNT;i++)
            slots[i] = i<4 ? 0x80000 + i*UDISK_ALLOCATION_BYTES : UINT32_MAX;
        udisk_build_secondary_chunk(slots,main_dump+0x40000);
        main_dump[0x5fff8]=2;
        uint8_t *h=main_dump+0x80000;
        load_fixture(disk,h,512);
        const uint32_t fields[]={0x200,0x02000000,0x02000000,0x62000,
                                0x62400,0x02380000,0x02380000,0x1a00};
        const uint32_t size=0x65840;
        memcpy(h+0x20,fields,sizeof fields);
        memcpy(h+0x80,&size,4);
        uint16_t crc=nrio_safe_mode_crc16(h,0x15e);
        memcpy(h+0x15e,&crc,2);
        marker=0x403fc;
        memcpy(h+marker,"==>> XuluMenu <<==",18);
        memset(main_dump+0x100000,0xa5,0x40000);
    }
    assert(!mkdir("short",0777));
    copy_image(disk,"short/XuluDisk.nds");
    memset(before,255,sizeof before);
    for (unsigned i=0;i<MAX_PAGES;i++)
        memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
    reset(true,false);
    if (capture) {
        const struct nrio_udisk_archive *old=nrio_identify_archived_udisk(
            read_short_sector,NULL,info.sectors,NRIO_RAW_SECONDARY_TABLE);
        assert(old && !strcmp(old->name,"Legacy XuluMenu (4 slots)") && !old->image_crc[0]);
    }
    reservation_verified=true;
    reservation_checks=0;
    nrio_manage_xuludisk("short",&info,snapshot_buffer,true);
    assert(reservation_checks && !backup_ready && !erases && !memcmp(before,flash,STORAGE) && !next_region("short"));
    reset(false,false);
    nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
    assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
    reset(true,false);
    reservation_verified=false;
    nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
    assert(!backup_ready && !erases && !memcmp(before,flash,STORAGE));
    reservation_verified=true;
    reset(true,false);
    lose_reservation=true;
    nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
    assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
    lose_reservation=false;
    reservation_verified=true;
    // A damaged map, missing footer or unknown compact ROM must stay untouched.
    const unsigned invalid[]={0x40000+4,0x40000+32*4,0x5fffc,0x80000+marker};
    for(unsigned i=0;i<sizeof invalid/sizeof *invalid;++i){
        reset(true,false);
        flash[raw_offset(invalid[i])]^=1;
        nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
        flash[raw_offset(invalid[i])]^=1;
        assert(!backup_ready && !erases && !memcmp(before,flash,STORAGE));
    }
    const unsigned changes[]={0x8008,0x40200,0x80000+0x1234,0x100008};
    for(unsigned i=0;i<sizeof changes/sizeof *changes;++i){
        reset(true,false);
        change_after_confirm=raw_offset(changes[i]);
        nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
        assert(backup_ready && !change_after_confirm && !erases);
    }
    const unsigned large[]={0x100000,0xc0000,0x80000,0x40000};
    const unsigned small[]={0x100000,0x120000,0xa0000,0xc0000,0xe0000,0x80000,0x40000};
    const unsigned *order=pages==128 ? large : small;
    unsigned blocks=sizeof stock/(pages*PAGE_SIZE)+1;
    for(unsigned i=0;i<blocks;i++){
        reset(true,false);
        failed_stage=NRIO_RAW_WRITE_ERASE;
        failed_page=order[i]/PAGE_SIZE;
        unsigned session=next_region("short");
        nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
        assert(backup_ready && erases==i+1 && !memcmp(order,erase_order,erases*sizeof(unsigned)));
        assert(!memcmp(before,flash,raw_offset(0x80000)));
        check_backup_order("short",session,&info,before,true,order);
    }
    reset(true,false);
    unsigned id=next_region("short");
    nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
    assert(backup_ready && erases==blocks && !memcmp(order,erase_order,blocks*sizeof(unsigned)));
    assert(!memcmp(before,flash,raw_offset(0x40000)));
    check_backup_order("short",id,&info,before,true,order);
    assert(nrio_recovery_read(0x40000/512,0x40000/512,main_dump));
    for(unsigned i=0;i<48;i++)assert(word(main_dump+i*4)==0x80000+i*0x4000);
    assert(word(main_dump+48*4)==UINT32_MAX);
    for(unsigned i=49*4;i<0x40000;i++)
        assert(main_dump[i]==before[raw_offset(0x40000+i)]);
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
    backup_ready=false;
    nrio_manage_xuludisk("short",&info,snapshot_buffer,false);
    assert(!backup_ready && erases==blocks && next_region("short")==id+1);
    erases=0;
    nrio_install_region("short",&info,snapshot_buffer,true,true);
    assert(backup_ready && erases==blocks-1 && !memcmp(before,flash,raw_offset(0x40000)));
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert(!memcmp(main_dump,stock,sizeof stock));
    printf("PASS short XuluMenu map: preview, cancel, invalid routes, late changes, erase faults, backup, expansion, repeat and stock rollback (%u pages, region-%03u)\n",pages,id);
    return 0;
}

static int linker_replay(const char *capture, const char *disk)
{
    identify_fixture(disk);
    pages = 128;
    struct nrio_raw_info info = {0x400000, pages * PAGE_RECORD_SIZE, 0x2555d5ec};
    assert(!mkdir("linker",0777));
    copy_image(disk,"linker/XuluDisk.nds");
    load_fixture(capture, main_dump, END);
    memset(before,255,sizeof before);
    for (unsigned i=0;i<MAX_PAGES;i++)
        memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
    reset(true,false);
    assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
    assert(!erases && !backup_ready);
#ifdef NRIO_TEST_DSI
    assert(nrio_setup_target_for(&info)==NRIO_SETUP_PATCH);
#endif
    uint32_t locations[2];
    assert(prepare_live_safe_mode(pages,work,&error,locations));
    assert(locations[0]==0x100 && locations[1]==0x1a1);
    backup_ready=true;
    assert(restore_safe_mode(pages,work,&error));
    memcpy(before,flash,sizeof before);
    reset(true,false);
    const char *universal=getenv("NRIO_LINKER_UNIVERSAL");
    if (universal) {
        load_fixture(universal,main_dump,0x14600);
        for (unsigned i=0;i<0x14600;i++) before[raw_offset(0x20000+i)]=main_dump[i];
        reset(true,false);
        puts("Testing DS-Linker with universal safe mode");
    }
    assert(nrio_setup_target_for(&info)==NRIO_SETUP_LINKER);
    assert(nrio_manage_xuludisk("linker",&info,snapshot_buffer,true));
    assert(!erases && !backup_ready && !next_region("linker"));
    reset(false,false);
    assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
    assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
    unsigned changes[]={0x20240,0x40000+72*4,0x50400,0x80000,0x90000,0x13ffff};
    for(unsigned i=0;i<sizeof changes/sizeof *changes;i++) {
        reset(true,false);
        flash[raw_offset(changes[i])] ^= 1;
        assert(nrio_setup_target_for(&info)==NRIO_SETUP_UNKNOWN);
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(!erases && !backup_ready);
        reset(true,false);
        change_after_confirm=raw_offset(changes[i]);
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(backup_ready && !erases && !change_after_confirm);
    }
    const struct { uint32_t id, sectors; } variants[]={
        {0x2514d3ad,0x200000},{0x2514dc98,0x100000},{0x2555d52c,0x400000}
    };
    for (unsigned i=0;i<sizeof variants/sizeof *variants;i++) {
        info.nand_id=variants[i].id;
        info.sectors=variants[i].sectors;
        reset(false,false);
        assert(nrio_setup_target_for(&info)==NRIO_SETUP_LINKER);
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
    }
    info.sectors=0x400000;
    for (unsigned i=0;i<2;i++) {
        info.nand_id=i?0x1514d5ec:0x2514d3ec;
        reset(true,false);
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(!backup_ready && !erases);
    }
    info.nand_id=0x2555d5ec;
    reset(true,false);
    info.nand_id++;
    assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
    assert(!erases && !backup_ready);
    info.nand_id--;
    const unsigned order[]={0xc0000,0x100000,0x80000};
    for (unsigned i=0;i<3;i++) {
        reset(true,false);
        failed_stage=NRIO_RAW_WRITE_ERASE;
        failed_page=order[i]/PAGE_SIZE;
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(backup_ready && erases==i+1 && !memcmp(order,erase_order,erases*sizeof(unsigned)));
        assert(!memcmp(before,flash,raw_offset(0x80000)));
    }
    reset(true,false);
    assert(nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
    assert(backup_ready && erases==3 && !memcmp(order,erase_order,sizeof order));
    assert(!memcmp(before,flash,raw_offset(0x80000)));
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
    assert(nrio_setup_target_for(&info)==NRIO_SETUP_FORMAT);
    flash[raw_offset(0x90000)]^=1;
    assert(nrio_setup_target_for(&info)==NRIO_SETUP_UNKNOWN);
    flash[raw_offset(0x90000)]^=1;
    backup_ready=false;
    nrio_manage_xuludisk("linker",&info,snapshot_buffer,true);
    assert(!backup_ready && erases==3);
#ifdef NRIO_TEST_DISK_PANEL
    assert(legacy_review && legacy_warning && legacy_complete && legacy_repeat);
    const char *previous = getenv("NRIO_LINKER_PREVIOUS");
    if (previous) {
        // Recreate an installed XuluDisk before the legacy FAT has been migrated.
        memset(main_dump,255,sizeof stock);
        FILE *prior=fopen(previous,"rb");
        assert(prior);
        size_t bytes=fread(main_dump,1,sizeof stock,prior);
        assert(bytes>=512 && bytes==word(main_dump+0x80) && fgetc(prior)==EOF && !ferror(prior));
        assert(!fclose(prior));
        uint32_t installed=nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX;
        assert(installed==NRIO_XULUDISK_CRC || !memcmp(main_dump+0x170,"XULUDISK",8));
        assert(fixture_disk_crc!=installed);
        memcpy(before,flash,sizeof before);
        for (unsigned off=0;off<sizeof stock;off+=PAGE_SIZE)
            memcpy(before+raw_offset(0x80000+off),main_dump+off,PAGE_SIZE);
        reset(true,false);
        assert(nrio_manage_xuludisk("linker",&info,snapshot_buffer,true));
        assert(!backup_ready && !erases);
        for (unsigned i=0;i<sizeof changes/sizeof *changes;i++) {
            reset(true,false);
            flash[raw_offset(changes[i])]^=1;
            assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
            assert(!backup_ready && !erases);
            reset(true,false);
            change_after_confirm=raw_offset(changes[i]);
            assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
            assert(backup_ready && !erases && !change_after_confirm);
        }
        reset(false,false);
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(backup_ready && !erases);
        reset(true,false);
        legacy_warning=legacy_complete=false;
        assert(nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(legacy_warning && legacy_complete && backup_ready && erases==3);
        assert(!memcmp(order,erase_order,sizeof order) && !memcmp(before,flash,raw_offset(0x80000)));
        assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
        assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
        legacy_repeat=backup_ready=false;
        assert(!nrio_install_unmapped_linker("linker",&info,snapshot_buffer));
        assert(legacy_repeat && !backup_ready && erases==3);
        puts("PASS DS-Linker XuluDisk update before formatting, including changed cart and repeat");
    }
    puts("PASS DS-Linker review, backup and format warning, post-install steps and repeat guidance");
#endif
    puts("PASS DS-Linker 1.23O patched safe mode, cancellation, fingerprints, late changes, erase faults and install");
    return 0;
}

// Unknown brand, firmware CRC and table revision. Only the verified extent
// and a separate recovery route qualify it for a manual replacement.
static void manual_disk_replay(const char *safe, const char *disk)
{
    identify_fixture(disk);
    static struct nrio_disk_review review;
    assert(!mkdir("manual",0777));
    copy_image(disk,"manual/XuluDisk.nds");
    memset(main_dump,255,sizeof main_dump);
    memcpy(main_dump+0x400,"DSGB",4);
    memcpy(main_dump+0x40c,"DSGB",4);
    map_fixture(safe,0x8000,0x20000,0x20000);
    map_fixture(disk,0x40000,0x80000,sizeof stock);
    uint32_t slots[UDISK_ALLOCATION_COUNT];
    for(unsigned i=0;i<UDISK_ALLOCATION_COUNT;i++)
        slots[i]=i<6 ? 0x80000+i*UDISK_ALLOCATION_BYTES : UINT32_MAX;
    udisk_build_secondary_chunk(slots,main_dump+0x40000);
    main_dump[0x5fff8]=9;
    for(unsigned i=0;i<6;i++) main_dump[0x81000+i*UDISK_ALLOCATION_BYTES]^=1;
    memset(before,255,sizeof before);
    for(unsigned i=0;i<MAX_PAGES;i++)
        memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
    for(pages=64;pages<=128;pages*=2) {
        struct nrio_raw_info info={pages==64?0x80000:0x100000,pages*PAGE_RECORD_SIZE,
                                  pages==64?0x1514daec:0x2514dcec};
        reset(true,false);
        const bool missing=pages==128;
        assert(nrio_setup_target_for(&info)==NRIO_SETUP_UNKNOWN);
        assert(!nrio_manage_xuludisk("manual",&info,snapshot_buffer,false));
        assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,missing));
        assert(!erases && !backup_ready);
        assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
        assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,!missing));
        assert(!erases && !backup_ready && !review.valid);
        assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
        info.nand_id++;
        assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,missing));
        info.nand_id--;
        assert(!erases && !backup_ready && !review.valid);
        // A shortened or overlapping map cannot establish ownership.
        reset(true,false);
        memset(flash+raw_offset(0x40000+32*4),255,4);
        assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
        assert(!erases && !backup_ready);
        reset(true,false);
        memcpy(flash+raw_offset(0x8000),flash+raw_offset(0x40000),4);
        assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
        assert(!erases && !backup_ready);
        const unsigned bad[]={0x400,0x40c,0x40004,0x5fffc};
        for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
            reset(true,false);
            flash[raw_offset(bad[i])]^=1;
            assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
            assert(!erases && !backup_ready && !review.valid);
        }
        const unsigned changed[]={0x20200,0x42000,0x80000,0x98000,0x13fff0};
        for(unsigned i=0;i<sizeof changed/sizeof *changed;i++){
            reset(true,false);
            assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
            assert(!backup_ready && !erases && review.valid);
            flash[raw_offset(changed[i])]^=1;
            assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,missing));
            assert(!backup_ready && !erases && !review.valid);
            reset(true,false);
            assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
            change_after_confirm=raw_offset(changed[i]);
            assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,missing));
            assert(backup_ready && !erases && !change_after_confirm);
        }
        reset(false,false);
        assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
        assert(!nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,missing));
        assert(backup_ready && !erases && !memcmp(before,flash,STORAGE));
        reset(true,false);
        assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,true,missing));
        assert(nrio_reviewed_xuludisk("manual",&info,snapshot_buffer,&review,false,missing));
        assert(backup_ready && erases==sizeof stock/(pages*PAGE_SIZE) && !review.valid);
        assert(erase_order[erases-1]==0x80000 && !memcmp(before,flash,raw_offset(0x80000)));
        assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
        assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
    }
    puts("PASS unfamiliar cart manual review, changed source, cancel, map preservation and verified XuluDisk on both geometries");
}

// Private interleaved block 0 plus two backup.info anchors. This test
// exercises mapped replacement, not execution of the missing secondary.
static int fpga_replay(const char *path, const char *replacement)
{
    fpga_anchors=true;
    pages=128;
    struct nrio_raw_info info={0x200000,NRIO_RAW_WORKSPACE_BYTES,0x2514d3ec};
    memset(before,255,sizeof before);
    FILE *f=fopen(path,"rb");
    assert(f && fread(before,1,info.workspace_bytes,f)==info.workspace_bytes);
    for (unsigned i=0;i<2;i++)
        assert(fread(before+raw_offset(i?0x80000:0x40000),1,512,f)==512);
    assert(fgetc(f)==EOF && !fclose(f));
    assert(!mkdir("fpga",0777));
    copy_image(replacement,"fpga/safe-replacement.nds");
    reset(true,false);
    // Valid aligned secondary entry pointing into the proposed sixth chunk.
    memcpy(flash+raw_offset(0x40000+4),flash+raw_offset(0x8000+5*4),4);
    nrio_install_region("fpga",&info,snapshot_buffer,false,false);
    assert(!erases && !backup_ready);
    const unsigned damage[]={0x8000+5*4,0x33e41,0x34010,0x20000+0x300,0x40000};
    for (unsigned i=0;i<sizeof damage/sizeof *damage;i++) {
        reset(true,false);
        flash[raw_offset(damage[i])]^=1;
        nrio_install_region("fpga",&info,snapshot_buffer,false,false);
        assert(!erases && !backup_ready);
        reset(true,false);
        change_after_confirm=raw_offset(damage[i]);
        nrio_install_region("fpga",&info,snapshot_buffer,false,false);
        assert(!erases && backup_ready && !change_after_confirm);
    }
    reset(false,false);
    nrio_install_region("fpga",&info,snapshot_buffer,false,false);
    assert(!erases && backup_ready && !memcmp(before,flash,STORAGE));
    reset(true,false);
    nrio_install_region("fpga",&info,snapshot_buffer,false,false);
    assert(erases==1 && !erase_order[0] && backup_ready);
    assert(!memcmp(before,flash,raw_offset(0x20000)));
    assert(!memcmp(before+raw_offset(0x34600),flash+raw_offset(0x34600),PAGE_SIZE-0x600));
    assert(!memcmp(before+raw_offset(0x34800),flash+raw_offset(0x34800),STORAGE-raw_offset(0x34800)));
    assert(nrio_inspect_boot(0x8000,info.sectors).handoff==NRIO_HANDOFF_DUAL);
    f=fopen(replacement,"rb");
    for (unsigned i=0;i<0x14600;i+=512) {
        assert(f && fread(work,1,512,f)==512);
        assert(!memcmp(work,flash+raw_offset(0x20000+i),512));
    }
    assert(!fclose(f));
    nrio_install_region("fpga",&info,snapshot_buffer,false,false);
    assert(erases==1);
    puts("PASS FPGA DS-Linker sixth chunk, occupied tail, changed maps, cancellation and retry");
    return 0;
}

// The eighth allocation holds the legacy menu marker and ARM7. The
// transport allows reads there but the mock NAND limits writes to six.
static int wide_replay(const char *capture,const char *disk)
{
    identify_fixture(disk);
    wide_menu=true;
    pages=128;
    const struct nrio_raw_info info={0x200000,pages*PAGE_RECORD_SIZE,0x2514d3ec};
    assert(!mkdir("wide",0777));
    copy_image(disk,"wide/XuluDisk.nds");
    FILE *in=fopen(capture,"rb");
    assert(in && fread(main_dump,1,END,in)==END);
    assert(fread(menu_tail,1,sizeof menu_tail,in)==sizeof menu_tail && !fclose(in));
    memset(before,255,sizeof before);
    for (unsigned i=0;i<MAX_PAGES;i++)
        memcpy(before+i*PAGE_RECORD_SIZE,main_dump+i*PAGE_SIZE,PAGE_SIZE);
    reset(false,false);
    nrio_manage_xuludisk("wide",&info,snapshot_buffer,false);
    assert(!erases && backup_ready && !memcmp(before,flash,STORAGE));
    // This menu's signature lies beyond the six target allocations.
    reset(true,false);
    assert(!memcmp(menu_tail+0x26220,"==>> XuluMenu <<==",18));
    menu_tail[0x26220]^=1;
    nrio_manage_xuludisk("wide",&info,snapshot_buffer,false);
    assert(!erases && !backup_ready);
    menu_tail[0x26220]^=1;
    const unsigned damage[]={0x40000+55*4,0x40000+64*4,0x5fffc};
    for(unsigned i=0;i<sizeof damage/sizeof *damage;i++) {
        reset(true,false);
        flash[raw_offset(damage[i])]^=1;
        nrio_manage_xuludisk("wide",&info,snapshot_buffer,false);
        assert(!erases && !backup_ready);
    }
    reset(true,false);
    change_after_confirm=raw_offset(0x40000+63*4);
    nrio_manage_xuludisk("wide",&info,snapshot_buffer,false);
    assert(!erases && backup_ready && !change_after_confirm);
    reset(true,false);
    nrio_manage_xuludisk("wide",&info,snapshot_buffer,false);
    assert(backup_ready && erases==3 && erase_order[2]==0x80000);
    assert(!memcmp(before,flash,raw_offset(0x80000)));
    assert(nrio_recovery_read(0x80000/512,sizeof stock/512,main_dump));
    assert((nrio_update_crc32(UINT32_MAX,main_dump,sizeof stock)^UINT32_MAX)==fixture_disk_crc);
    backup_ready=false;
    nrio_manage_xuludisk("wide",&info,snapshot_buffer,false);
    assert(erases==3 && !backup_ready);
    puts("PASS extended hidden XuluMenu, cancel, damaged map, late changes, install and repeat");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc==4 && !strcmp(argv[1],"--wide")) return wide_replay(argv[2],argv[3]);
    if (argc==4 && !strcmp(argv[1],"--fpga")) return fpga_replay(argv[2],argv[3]);
    if (argc==4 && !strcmp(argv[1],"--manual")) {
        manual_disk_replay(argv[2],argv[3]);
        return 0;
    }
    if (argc==4 && !strcmp(argv[1],"--linker"))
        return linker_replay(argv[2],argv[3]);
    if (argc==5 && !strcmp(argv[1],"--short-menu"))
        return short_menu(argv[2],argv[3],argv[4],NULL);
    if (argc==5 && !strcmp(argv[1],"--synthetic-short-menu"))
        return short_menu(NULL,argv[3],argv[4],argv[2]);
    if (argc==6 && !strcmp(argv[1],"--map-variants"))
        return check_map_variants(argv[2],argv[3],argv[4],argv[5]);
    if (argc == 4 && !strcmp(argv[1], "--sunny-recovery"))
        return sunny_recovery_replay(argv[2],argv[3]);
    if (argc == 3 && !strcmp(argv[1], "--sunny-review"))
        return sunny_review_replay(argv[2]);
    if ((argc == 5 || argc == 6) && !strcmp(argv[1], "--disk-manager"))
        return check_disk_manager(argv[2],argv[3],argv[4],argc==6 ? argv[5] : NULL);
    if (argc == 4 && !strcmp(argv[1], "--stock-repair")) return check_stock_repair(argv[2], argv[3]);
    if ((argc == 4 || argc == 5) && !strcmp(argv[1], "--xuludisk"))
        return check_xuludisk(argv[2], argv[3], argc == 5 ? argv[4] : NULL);
    assert(argc >= 6 && argc <= 9);
    load_fixture(argv[5], blank_map, sizeof(blank_map));
    load_fixture(argv[4], stock, sizeof(stock));
    load_fixture(argv[1], main_dump, END);
    load_fixture(argv[2], workspace, 64 * SPARE_SIZE);
    memset(before, 0xff, sizeof(before));
    for (unsigned i = 0; i < MAX_PAGES; ++i) {
        memcpy(before + i * PAGE_RECORD_SIZE, main_dump + i * PAGE_SIZE, PAGE_SIZE);
        if (i < 64) memcpy(before + i * PAGE_RECORD_SIZE + PAGE_SIZE, workspace + i * SPARE_SIZE, SPARE_SIZE);
    }
    for (pages = 64; pages <= 128; pages *= 2) {
        const struct nrio_raw_info info = {0x40000, pages * PAGE_RECORD_SIZE, 0x1d80f1ad};
        reset(false, false);
        const bool automatic = !access("stage2.bin", F_OK);
        if (automatic) {
            reset(true, false);
            bad_stage = true;
            assert(!nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));
            assert(!backup_ready && !erases);
            bad_stage = false;
            // Matching copies of an unsupported value are still invalid.
            for (unsigned i=1; i<=5; i+=i==1 ? 3 : 1)
                flash[i*PAGE_RECORD_SIZE+PAGE_SIZE+55] = 0x10;
            assert(!nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));
            assert(!backup_ready && !erases);
            reset(true, false);
            flash[5 * PAGE_RECORD_SIZE + PAGE_SIZE + 55] ^= 8;
            assert(!nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));
            assert(!backup_ready && !erases);
            reset(true, false);
            char name[80];
            snprintf(name,sizeof(name),"%s/safe-replacement.nds",argv[3]);
            FILE *invalid = fopen(name,"wb");
            assert(invalid && !fclose(invalid));
            assert(!nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));
            assert(!backup_ready && !erases && !unlink(name));
            reset(false, false);
        }
        unsigned preview_id = next_region(argv[3]);
        assert(nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, true));
        assert(!backup_ready && !erases && next_region(argv[3]) == preview_id);
        nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false);
        assert(backup_ready && !erases && !memcmp(flash, before, STORAGE));

        reset(true, false);
        flash[0x20000 / PAGE_SIZE * PAGE_RECORD_SIZE] = 0x42;
        nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false);
        assert(!backup_ready && !erases);

        const unsigned tail = (0x13f800 / PAGE_SIZE) * PAGE_RECORD_SIZE;
        // Only the XuluMenu fixture has the offending page outside its live ROM.
        if (word(main_dump + 0x40000) == 0xea00002e) {
            reset(false, false);
            flash[tail] = 0xfc;
            nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false);
            assert(backup_ready && !erases && flash[tail] == 0xfc);
            reset(true, false);
            flash[tail] = 0x42;
            const unsigned gap = 0x60000 / PAGE_SIZE * PAGE_RECORD_SIZE;
            flash[gap] = 0x61;
            nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false);
            assert(erases && flash[tail] == stock[0xbf800] && flash[gap] == 0x61);
            reset(true, false);
            flash[tail + PAGE_SIZE + 1] = 0xfe;
            nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false);
            assert(!backup_ready && !erases);
        }

        reset(true, true);
        unsigned interrupted_session = next_region(argv[3]);
        assert(!nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));
        assert(erases == 1 && erase_order[0] == 0x80000 &&
               error.stage == NRIO_RAW_WRITE_VERIFY_DATA && !memcmp(flash, before, 0x80000 / PAGE_SIZE * PAGE_RECORD_SIZE));
        fail_verify = false;
        memset(&error, 0, sizeof(error));
        erases = 0;
        nrio_restore_conversion(argv[3], interrupted_session, &info, snapshot_buffer);
        assert(erases == 1 && !memcmp(flash, before, STORAGE));

        reset(true, false);
        const unsigned after_table = 0x18000 / PAGE_SIZE * PAGE_RECORD_SIZE;
        flash[after_table] = 0x24;
        unsigned saved_session = next_region(argv[3]);
        assert(nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));
        assert(erases == (pages == 64 ? 9 : 5) && erase_order[erases-1] == 0);
        assert(flash[after_table] == 0x24);
        uint8_t sector[SECTOR_SIZE];
        for (unsigned i = 0; i < sizeof(blank_map) / SECTOR_SIZE; ++i) {
            assert(nrio_recovery_read(0x8000 / SECTOR_SIZE + i, 1, sector));
            unsigned skip = i ? 0 : 8 * 4;
            assert(!memcmp(sector + skip, blank_map + i * SECTOR_SIZE + skip, SECTOR_SIZE - skip));
            if (!i) {
                for (unsigned j = 0; j < 8; ++j) assert(word(sector + j * 4) == 0x20000 + j * 0x4000);
                assert(word(sector + 32) == UINT32_MAX);
            }
        }
        if (automatic) {
            struct nrio_boot_rom boot = nrio_inspect_boot(0x8000, info.sectors);
            assert(boot.handoff == NRIO_HANDOFF_DUAL);
            assert(boot.arm7_address == 0x34200);
            struct nrio_safe_mode_identity identity;
            assert(nrio_safe_mode_identity(info.sectors, &boot, &identity));
            assert(identity.arm9_crc == 0x7aa1f862);
            // Read back actual mapped main bytes for the independent prototype hash.
            char output[80];
            snprintf(output, sizeof(output), "%s/boot-%u.bin", argv[3], pages);
            FILE *rom = fopen(output, "wb");
            assert(rom);
            for (unsigned off=0;off<boot.size;off+=SECTOR_SIZE) {
                assert(nrio_recovery_read((boot.address+off)/SECTOR_SIZE,1,sector));
                assert(fwrite(sector,1,SECTOR_SIZE,rom)==SECTOR_SIZE);
            }
            assert(!fclose(rom));
            // Manual replacement must work without an SD image. A stale
            // override, conflicting signal or damaged bundle must stop it.
            char manual[32], path[80];
            snprintf(manual,sizeof manual,"manual-%u-%02x",pages,flash[PAGE_RECORD_SIZE+PAGE_SIZE+55]);
            assert(!mkdir(manual,0777));
            unsigned pos=raw_offset(0x20420);
            // Simulate a stock-style main-only update with no ECC for this sector.
            memset(flash+raw_offset(0x20000)+PAGE_SIZE+32,255,16);
            flash[pos]^=1;
            unsigned prior=erases;
            backup_ready=false;
            snprintf(path,sizeof path,"%s/safe-replacement.nds",manual);
            FILE *bad=fopen(path,"wb");
            assert(bad && !fclose(bad));
            nrio_install_region(manual,&info,snapshot_buffer,false,false);
            assert(!backup_ready && erases==prior && !unlink(path));
            bad_stage=true;
            nrio_install_region(manual,&info,snapshot_buffer,false,false);
            assert(!backup_ready && erases==prior);
            bad_stage=false;
            flash[5*PAGE_RECORD_SIZE+PAGE_SIZE+55]^=8;
            nrio_install_region(manual,&info,snapshot_buffer,false,false);
            assert(!backup_ready && erases==prior);
            flash[5*PAGE_RECORD_SIZE+PAGE_SIZE+55]^=8;
            nrio_install_region(manual,&info,snapshot_buffer,false,false);
            assert(backup_ready && erases==prior+1);
            FILE *reference=fopen(output,"rb");
            assert(reference);
            for (unsigned off=0;off<boot.size;off+=SECTOR_SIZE) {
                assert(fread(sector,1,SECTOR_SIZE,reference)==SECTOR_SIZE);
                assert(!memcmp(flash+raw_offset(boot.address+off),sector,SECTOR_SIZE));
            }
            assert(!fclose(reference));
            backup_ready=false;
            nrio_install_region(manual,&info,snapshot_buffer,false,false);
            assert(!backup_ready && erases==prior+1);
            puts("PASS manual universal image, bad override, conflicts and damaged bundle");
            // Damage the new wait loop. No universal or legacy classification.
            const unsigned where = raw_offset(boot.arm7_address)+0x6c+0x1c;
            flash[where] ^= 1;
            assert(nrio_inspect_boot(0x8000,info.sectors).kind == NRIO_BOOT_UNKNOWN);
            flash[where] ^= 1;
            assert(boot.size == 0x14600);
            assert(nrio_recovery_read(0x20000 / SECTOR_SIZE, 1, sector));
            assert(word(sector+0x68)==0);
        }
        assert(nrio_inspect_boot(0x8000, info.sectors).kind == NRIO_BOOT_PATCHED);
        assert(nrio_recovery_read(0x40000 / SECTOR_SIZE, 1, sector));
        assert(word(sector) == 0x80000 && word(sector+47*4) == 0x13c000 && word(sector+48*4) == UINT32_MAX);
        for (unsigned i = 0; i < sizeof(blank_map) / SECTOR_SIZE; ++i) {
            assert(nrio_recovery_read(0x40000 / SECTOR_SIZE + i, 1, sector));
            for (unsigned j = 0; j < SECTOR_SIZE; j += 4) {
                unsigned off = i * SECTOR_SIZE + j;
                assert(word(sector + j) == (off < 48 * 4 ? 0x80000 + off / 4 * 0x4000 :
                                                            word(blank_map + off)));
            }
        }
        for (unsigned i = 0; i < NRIO_ASSET_UDISK_CHUNKS; ++i) {
            assert(nrio_recovery_read((0x80000 + i * UDISK_ALLOCATION_BYTES) / SECTOR_SIZE, 1, sector));
            assert(!memcmp(sector, stock + i * UDISK_ALLOCATION_BYTES, SECTOR_SIZE));
        }
        assert(nrio_inspect_boot(0x40000, info.sectors).kind == NRIO_BOOT_UDISK);
        for (unsigned i = 0; i < sizeof(stock) / SECTOR_SIZE; ++i) {
            assert(nrio_recovery_read(0x80000 / SECTOR_SIZE + i, 1, sector));
            assert(!memcmp(sector, stock + i * SECTOR_SIZE, SECTOR_SIZE));
        }
        assert(!memcmp(flash, before, 0x8000 / PAGE_SIZE * PAGE_RECORD_SIZE));
        erases = 0;
        unsigned foreign_byte = 0x80000 / PAGE_SIZE * PAGE_RECORD_SIZE;
        flash[foreign_byte] ^= 0x20;
        nrio_restore_conversion(argv[3], saved_session, &info, snapshot_buffer);
        assert(!erases);
        flash[foreign_byte] ^= 0x20;
        allow_write = false;
        nrio_restore_conversion(argv[3], saved_session, &info, snapshot_buffer);
        assert(!erases);
        allow_write = true;
        nrio_restore_conversion(argv[3], saved_session, &info, snapshot_buffer);
        assert(erases && erase_order[erases - 1] == 0 && flash[after_table] == 0x24);
        flash[after_table] = before[after_table];
        assert(!memcmp(flash, before, STORAGE));

        if (argc >= 7) {
            reset(true, false);
            assert(nrio_convert_direct_boot(argv[3], &info, snapshot_buffer, false));

            // Model a board with a nonstandard tail and preserve both main
            // and spare bytes when the full erase block is reconstructed.
            const size_t map_start = 0x40000 / PAGE_SIZE * PAGE_RECORD_SIZE;
            const size_t tail_start = 0x44000 / PAGE_SIZE * PAGE_RECORD_SIZE;
            const size_t footer = 0x5f800 / PAGE_SIZE * PAGE_RECORD_SIZE + 0x7f8;
            flash[map_start + 511] = 0x39;
            flash[tail_start] = 0x52;
            flash[tail_start + PAGE_SIZE + 12] = 0x8c;
            flash[footer] = 2;
            const uint32_t before_map_tail = nrio_update_crc32(UINT32_MAX,
                flash + map_start + PAGE_RECORD_SIZE, pages * PAGE_RECORD_SIZE - PAGE_RECORD_SIZE);
            char replacement[1024];
            snprintf(replacement, sizeof(replacement), "%s/udisk-replacement.nds", argv[3]);
            FILE *src = fopen(argv[6], "rb"), *dst = fopen(replacement, "wb");
            assert(src && dst);
            size_t n, replacement_size = 0;
            while ((n = fread(sector, 1, sizeof(sector), src))) {
                assert(fwrite(sector, 1, n, dst) == n);
                replacement_size += n;
            }
            assert(!ferror(src) && !fclose(src) && !fclose(dst) && replacement_size == 0x79440);

            erases = 0;
            backup_ready = false;
            const size_t marker = map_start + PAGE_RECORD_SIZE + PAGE_SIZE;
            assert(flash[marker] == 0xff);
            flash[marker] = 0;
            nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
            assert(!backup_ready && !erases && flash[marker] == 0);
            flash[marker] = 0xff;

            allow_write = false;
            nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
            assert(backup_ready && !erases); // Preflight reached confirmation.
            allow_write = true;
            const unsigned install_session = next_region(argv[3]);
            nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
            assert(erases == (pages == 64 ? 5 : 3) && erase_order[erases - 1] == 0x40000);
            char log_path[1024], log_text[4096];
            snprintf(log_path, sizeof(log_path), "%s/region-%03u/SESSION.TXT", argv[3], install_session);
            FILE *log = fopen(log_path, "rb");
            assert(log);
            const size_t log_size = fread(log_text, 1, sizeof(log_text) - 1, log);
            assert(feof(log) && !ferror(log) && !fclose(log));
            log_text[log_size] = '\0';
            const char *payload_log = strstr(log_text, "Checking and writing uDisk payload 0x00080000.");
            const char *table_log = strstr(log_text, "Checking and writing Secondary table 0x00040000.");
            assert(payload_log && table_log && payload_log < table_log);
            assert(!strstr(log_text, "uDisk payload 0x00040000"));
            assert(nrio_inspect_boot(0x40000, info.sectors).kind == NRIO_BOOT_COMPACT);
            assert(word(flash + map_start + 32 * 4) == UINT32_MAX);
            assert(word(flash + map_start + 48 * 4) == UINT32_MAX);
            assert(flash[map_start + 511] == 0x39 && flash[footer] == 2);
            assert(nrio_update_crc32(UINT32_MAX, flash + map_start + PAGE_RECORD_SIZE,
                                     pages * PAGE_RECORD_SIZE - PAGE_RECORD_SIZE) == before_map_tail);
            if (argc == 8) {
                const size_t padded = 0xfc000 / PAGE_SIZE * PAGE_RECORD_SIZE;
                const size_t extra = 0xe0000 / PAGE_SIZE * PAGE_RECORD_SIZE;
                // Same-size reinstall must recognize the mapped padding.
                flash[padded] = 0x97;
                erases = 0;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(erases == 1 && flash[padded] == 0xff);
                // The smaller build does not own the other half of a
                // 256 KiB erase block. Preserve both main and spare there.
                flash[extra] = 0xc5;
                flash[extra + PAGE_SIZE + 12] = 0x87;
                flash[padded] = 0x72;
                src = fopen(argv[7], "rb");
                dst = fopen(replacement, "wb");
                assert(src && dst);
                replacement_size = 0;
                while ((n = fread(sector, 1, sizeof(sector), src))) {
                    assert(fwrite(sector, 1, n, dst) == n);
                    replacement_size += n;
                }
                assert(!ferror(src) && !fclose(src) && !fclose(dst));
                assert(replacement_size > 0x40000 && replacement_size <= 0x60000);
                erases = 0;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(erases && erase_order[erases - 1] == 0x40000);
                assert(word(flash + map_start + 24 * 4) == UINT32_MAX);
                assert(flash[extra] == 0xc5 && flash[extra + PAGE_SIZE + 12] == 0x87 &&
                       flash[padded] == 0x72);
                // Reinstall from the shrunk map. This time the tail is not
                // part of any current map, so the old preflight rejected it.
                backup_ready = false;
                erases = 0;
                allow_write = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(backup_ready && !erases && flash[extra] == 0xc5);
                allow_write = true;
                // Keep the foreign-data stop when a later payload actually
                // needs that now-unmapped allocation.
                src = fopen(argv[6], "rb");
                dst = fopen(replacement, "wb");
                assert(src && dst);
                while ((n = fread(sector, 1, sizeof(sector), src)))
                    assert(fwrite(sector, 1, n, dst) == n);
                assert(!ferror(src) && !fclose(src) && !fclose(dst));
                erases = 0;
                backup_ready = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(!backup_ready && !erases && flash[extra] == 0xc5);
            }
            if (argc == 9) {
                // The stock tail at 0x100000 survives the compact install.
                // Exercise compact -> full -> compact -> different full.
                const size_t tail = 0x100000 / PAGE_SIZE * PAGE_RECORD_SIZE;
                char previous[1024];
                snprintf(previous, sizeof(previous), "%s/udisk-previous.nds", argv[3]);

                copy_image(argv[7], replacement);
                flash[tail] ^= 1;
                erases = 0;
                backup_ready = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(!backup_ready && !erases);
                flash[tail] ^= 1;

                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(backup_ready && erases && erase_order[erases - 1] == 0x40000);
                assert(word(flash + map_start + 32 * 4) == 0x100000);
                assert(word(flash + map_start + 48 * 4) == UINT32_MAX);
                const uint32_t original_tail = nrio_update_crc32(UINT32_MAX, flash + tail,
                    2 * UDISK_ALLOCATION_BYTES / PAGE_SIZE * PAGE_RECORD_SIZE);
                copy_image(argv[6], replacement);
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(word(flash + map_start + 32 * 4) == UINT32_MAX);
                assert(nrio_update_crc32(UINT32_MAX, flash + tail,
                    2 * UDISK_ALLOCATION_BYTES / PAGE_SIZE * PAGE_RECORD_SIZE) == original_tail);

                copy_image(argv[7], replacement);
                erases = 0;
                backup_ready = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(backup_ready && erases && word(flash + map_start + 32 * 4) == 0x100000);

                copy_image(argv[6], replacement);
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                copy_image(argv[8], replacement);
                erases = 0;
                backup_ready = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(!backup_ready && !erases);

                copy_image(argv[7], previous);
                flash[tail + PAGE_SIZE] = 0;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(!backup_ready && !erases); // Foreign spare still blocks.
                flash[tail + PAGE_SIZE] = 0xff;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(backup_ready && erases && erase_order[erases - 1] == 0x40000);
                assert(word(flash + map_start + 47 * 4) == 0x13c000);
                assert(word(flash + map_start + 48 * 4) == UINT32_MAX);
                assert(nrio_update_crc32(UINT32_MAX, flash + map_start + PAGE_RECORD_SIZE,
                    pages * PAGE_RECORD_SIZE - PAGE_RECORD_SIZE) == before_map_tail);
                assert(unlink(previous) == 0);

                // Without a matching reference, prove stock FTL bounds,
                // retain a byte-exact backup, then stage expansion first.
                erases = 0;
                copy_image(argv[6], replacement);
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(word(flash + map_start + 32 * 4) == UINT32_MAX);
                flash[tail] ^= 1;
                const uint8_t original = flash[tail];
                copy_image(argv[8], replacement);
                backup_ready = false;
                erases = 0;
                reservation_checks = 0;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(reservation_checks == 1 && !backup_ready && !erases);

                reservation_verified = true;
                flash[tail + PAGE_SIZE] = 0;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(!backup_ready && !erases);
                flash[tail + PAGE_SIZE] = 0xff;

                allow_write = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(backup_ready && !erases && flash[tail] == original);
                assert(word(flash + map_start + 32 * 4) == UINT32_MAX);
                allow_write = true;
                const unsigned expansion_session = next_region(argv[3]);
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(erases >= 2 && erase_order[0] == 0x100000 &&
                       erase_order[erases - 1] == 0x40000);
                assert(word(flash + map_start + 48 * 4) == UINT32_MAX);

                snprintf(log_path, sizeof(log_path), "%s/region-%03u/blocks.bin",
                         argv[3], expansion_session);
                FILE *backup = fopen(log_path, "rb");
                assert(backup);
                uint8_t header[12 + 16];
                assert(fread(header, 1, sizeof(header), backup) == sizeof(header));
                assert(word(header + 12) == 0x100000 / SECTOR_SIZE);
                assert(fgetc(backup) == original && !fclose(backup));

                // The same runtime can boot via a populated primary
                // table and an erased secondary table on direct carts.
                const size_t primary_map = 0x8000 / PAGE_SIZE * PAGE_RECORD_SIZE;
                erases = 0;
                copy_image(argv[6], replacement);
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(word(flash + map_start + 32 * 4) == UINT32_MAX);
                memcpy(flash + primary_map, flash + map_start, SECTOR_SIZE);
                for (unsigned page = 0; page < 0x4000 / PAGE_SIZE; ++page)
                    memset(flash + primary_map + page * PAGE_RECORD_SIZE + PAGE_SIZE, 0xff, SPARE_SIZE);
                memset(flash + map_start, 0xff, (0x4000 / PAGE_SIZE) * PAGE_RECORD_SIZE);
                copy_image(argv[8], replacement);
                flash[tail] ^= 1;
                erases = 0;
                backup_ready = false;
                nrio_install_custom_udisk(argv[3], &info, snapshot_buffer);
                assert(backup_ready && erases >= 2 && erase_order[0] == 0x100000 &&
                       erase_order[erases - 1] == 0);
                assert(word(flash + primary_map + 32 * 4) == 0x100000);
                assert(word(flash + map_start) == UINT32_MAX);
                reservation_verified = false;
            }
            assert(unlink(replacement) == 0);
        }
    }
    puts("Direct-boot conversion replay passed for both erase geometries.");
    if (argc >= 7) puts("Custom uDisk replace preserved the map tail for both erase geometries.");
    if (argc == 8) puts("Mapped padding, untouched NAND tail and unmapped expansion checks passed.");
    if (argc == 9) puts("Compact-to-full upgrade passed with known tails and staged reserved blocks.");
}
