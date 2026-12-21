/* Replay conversion against local raw-main, spare, safe ROM and stock uDisk fixtures.
   The ROM and dump fixtures are supplied locally and aren't redistributed. */
#include "recovery/region-recovery.h"
#include "recovery_nand/raw_nand.h"
#include "common/assets/bundle-assets.h"
#include "udisk/updater.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { END = 0x140000, MAX_PAGES = END / PAGE_SIZE, STORAGE = MAX_PAGES * PAGE_RECORD_SIZE };
static uint8_t flash[STORAGE], before[STORAGE], main_dump[END], workspace[NRIO_RAW_WORKSPACE_BYTES];
static uint8_t stock[0xc0000], blank_map[UDISK_MAP_BYTES];
static uint8_t snapshot_buffer[NRIO_RAW_WORKSPACE_BYTES], work[NRIO_RAW_WORKSPACE_BYTES];
static struct nrio_raw_write_error error;
static uint32_t pages, loaded, erase_order[12], erases;
static bool backup_ready, fail_verify, allow_write, reservation_verified;
static unsigned reservation_checks;

static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
bool nand_load_page(u32 page, bool spare)
{
    (void)spare;
    assert(page < MAX_PAGES);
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
    return true;
}
bool nand_erase_block(u32 page)
{
    assert(allow_write && backup_ready && !(page % pages));
    assert(erases < sizeof(erase_order) / sizeof(*erase_order));
    erase_order[erases++] = page * PAGE_SIZE;
    memset(flash + page * PAGE_RECORD_SIZE, 0xff, pages * PAGE_RECORD_SIZE);
    return true;
}
bool nand_program_page(u32 page, const u8 *in)
{
    assert(erases && page >= erase_order[erases - 1] / PAGE_SIZE &&
           page < erase_order[erases - 1] / PAGE_SIZE + pages);
    memcpy(flash + page * PAGE_RECORD_SIZE, in, PAGE_RECORD_SIZE);
    return true;
}
uint32_t nrio_recovery_pages_per_block(void) { return pages; }
static unsigned fail_header_read;
bool nrio_recovery_read(uint32_t sector, uint32_t count, void *out)
{
    if (sector == 0x80000 / SECTOR_SIZE && fail_header_read && !--fail_header_read)
        return false;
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
static char damage_backup[96];
static unsigned change_after_confirm;
bool nrio_confirm_write(void)
{
    backup_ready = true;
    if (change_after_confirm) {
        flash[change_after_confirm] ^= 1;
        change_after_confirm = 0;
    }
    if (damage_backup[0]) {
        FILE *f = fopen(damage_backup, "r+b");
        assert(f && !fseek(f, -1, SEEK_END));
        int last = fgetc(f);
        assert(last != EOF && !fseek(f, -1, SEEK_END));
        assert(fputc(last ^ 1, f) != EOF && !fclose(f));
        damage_backup[0] = 0;
    }
    return allow_write;
}
void nrio_region_screen(const char *title) { puts(title); }

uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *data, size_t size)
{
    while (size--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return crc;
}
/* Use the same raw stock payload that the build embeds. */
bool nrio_asset_expand(unsigned id, void *out, size_t length)
{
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
}
static unsigned next_region(const char *root)
{
    char path[100];
    struct stat st;
    for (unsigned i = 0; i < 100; ++i) {
        snprintf(path, sizeof(path), "%s/region-%03u", root, i);
        if (stat(path, &st)) return i;
    }
    abort();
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

static void check_region_backup(unsigned session, const struct nrio_raw_info *info)
{
    char path[96];
    snprintf(path, sizeof path, "replay/region-%03u/blocks.bin", session);
    FILE *f = fopen(path, "rb");
    uint8_t tag[12];
    assert(f && fread(tag, 1, sizeof tag, f) == sizeof tag && !memcmp(tag, "NRIOREG1", 8));
    unsigned blocks = sizeof stock / (pages * PAGE_SIZE);
    assert(word(tag + 8) == blocks + 1);
    for (unsigned i = 0; i <= blocks; ++i) {
        unsigned address = i == blocks ? 0x40000 : 0x80000 + i * pages * PAGE_SIZE;
        uint32_t header[4];
        assert(fread(header, 1, sizeof header, f) == sizeof header);
        assert(header[0] == address / SECTOR_SIZE && header[1] == info->nand_id);
        assert(header[2] == info->workspace_bytes && header[2] <= sizeof workspace);
        assert(fread(workspace, 1, header[2], f) == header[2]);
        assert(!memcmp(workspace, before + raw_offset(address), header[2]));
        assert(header[3] == nrio_update_crc32(UINT32_MAX, workspace, header[2]));
    }
    assert(fgetc(f) == EOF && !ferror(f) && !fclose(f));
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
        check_region_backup(session, &info);
        assert(backup_ready && erases);
        assert(!memcmp(flash, before, raw_offset(0x40000)));
        assert(!memcmp(flash + raw_offset(0x60000), before + raw_offset(0x60000),
                       raw_offset(0x80000) - raw_offset(0x60000)));
        assert(nrio_inspect_boot(0x40000, info.sectors).kind == NRIO_BOOT_UDISK);
        assert(nrio_recovery_read(0x80000 / SECTOR_SIZE, sizeof stock / SECTOR_SIZE, main_dump));
        assert(!memcmp(main_dump, stock, sizeof stock));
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
        snprintf(damage_backup, sizeof damage_backup, "stock/region-%03u/blocks.bin",
                 next_region("stock"));
        nrio_install_region("stock", &info, snapshot_buffer, true, false);
        assert(backup_ready && !damage_backup[0] && !erases && !memcmp(flash, before, STORAGE));
        reset(true, true);
        nrio_install_region("stock", &info, snapshot_buffer, true, false);
        assert(erases == 1 && erase_order[0] == 0x80000 && error.stage == NRIO_RAW_WRITE_VERIFY_DATA);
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

static int check_disk_manager(const char *safe, const char *disk, const char *payload)
{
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
        reset(true,false);
        change_after_confirm = raw_offset(0x8008);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(backup_ready && !change_after_confirm && !erases);
        reset(true,false);
        nrio_manage_xuludisk("manager",&info,snapshot_buffer,false);
        assert(backup_ready && erases && !memcmp(before,flash,raw_offset(0x40000)));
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
    }
    puts("PASS XuluDisk Manager review, corruption, cancel, install, repeat and return to stock");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "--disk-manager"))
        return check_disk_manager(argv[2],argv[3],argv[4]);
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
