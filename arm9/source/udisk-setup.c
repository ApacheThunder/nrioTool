#include <nds.h>

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <zlib.h>

#include "slot1-watch.h"
#include "cart-dldi.h"
#include "launch-check.h"
#include "region-recovery.h"
#include "bundle-assets.h"
#include "recovery_nand/raw_nand.h"
#include "srl-dump.h"
#include "udisk-setup.h"
#include "xulu-install.h"
#include "udisk-setup-io.h"

/* Stock uDisk uses the first numbered autorun slot before trying XMenu. */
#define CART_AUTORUN "cart:/autorun1.nds"
#define CART_BOOT "cart:/boot.nds"

static const struct nrio_file_id stock_updater = {0xe5400, UINT32_C(0x1994e314)};
static FILE *log_file;

static void report(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    if (log_file) {
        va_start(args, format);
        vfprintf(log_file, format, args);
        va_end(args);
        fflush(log_file);
    }
}

static void close_log(void)
{
    if (log_file) fclose(log_file);
    log_file = NULL;
}

static bool table_spare_ok(const uint8_t spare[SPARE_SIZE])
{
    uint8_t marker = spare[11];
    if (marker != spare[15] && spare[7] == spare[15]) marker = spare[7];
    return (spare[0] == 0x55 || spare[2] == 0x55) &&
           (spare[1] == 0xaa || spare[3] == 0xaa) && marker == 0xab;
}

/* Quick spare/footer preflight for both mount modes. The shared driver
   still verifies the full candidate map before accepting any I/O. */
static bool filesystem_table_present(const struct nrio_raw_info *info, struct nrio_fat_check *check)
{
    struct nrio_fat_check unused = {0};
    if (!check) check = &unused;
    uint32_t pages = nrio_recovery_pages_per_block();
    if (pages != 64 && pages != 128) return false;
    uint32_t erase_size = pages * PAGE_SIZE;
    uint32_t base = pages == 128 ? 0x1000000 : 0x800000;
    if (info->sectors <= base / SECTOR_SIZE) return false;
    uint32_t data_blocks = (info->sectors - base / SECTOR_SIZE) / (erase_size / SECTOR_SIZE);
    uint8_t spare[SPARE_SIZE], sector[SECTOR_SIZE];

    for (uint32_t address = base - 0x100000; address < base; address += erase_size) {
        uint32_t page = address / PAGE_SIZE;
        if (!nand_load_page(page, true) || !nand_read_spare(spare)) {
            ++check->read_errors;
            continue;
        }
        if (!table_spare_ok(spare)) continue;
        ++check->markers;
        if (!nand_load_page(page + 31, true) || !nand_read_spare(spare)) {
            ++check->read_errors;
            continue;
        }
        if (!table_spare_ok(spare)) {
            ++check->rejected;
            continue;
        }
        if (!nrio_recovery_read((address + 0xfe00) / SECTOR_SIZE, 1, sector)) {
            ++check->read_errors;
            continue;
        }
        uint32_t end = ((uint32_t)sector[510] << 24) | ((uint32_t)sector[511] << 16);
        bool valid = end >= base && !((end - base) % erase_size);
        if (valid) {
            uint32_t count = (end - base) / erase_size;
            valid = count >= 64 && count <= data_blocks;
        }
        if (valid) {
            check->map_address = address;
            return true;
        }
        ++check->rejected;
    }
    return false;
}

static enum nrio_cart_filesystem check_filesystem(struct nrio_fat_check *check)
{
    struct nrio_raw_info info;
    if (!nrio_srl_open(&info)) return NRIO_CART_FS_PROBE_FAILED;
    bool ready = filesystem_table_present(&info, check);
    nrio_recovery_shutdown();
    return ready ? NRIO_CART_FS_READY : NRIO_CART_FS_NO_MAP;
}

enum nrio_cart_filesystem nrioTool_check_cart_filesystem(void) { return check_filesystem(NULL); }
enum nrio_cart_filesystem nrioTool_check_report_filesystem(struct nrio_fat_check *check)
{
    *check = (struct nrio_fat_check){0};
    return check_filesystem(check);
}

static bool mount_cart(void)
{
    enum nrio_cart_filesystem fs = nrioTool_check_cart_filesystem();
    if (fs != NRIO_CART_FS_READY) {
        report(fs == NRIO_CART_FS_PROBE_FAILED ? "Could not probe Slot-1 NAND.\n"
                                              : "No usable cart FAT map.\n");
        report("No files changed. See Check Cart.\n");
        return false;
    }
    report("Mounting the cart filesystem...\n");
    if (nrioTool_mount_setup_cart()) {
        report("Cart mounted at cart:/.\n");
        return true;
    }
    report("Cart mount failed.\nNo files changed.\n");
    return false;
}

static void remove_updater(void)
{
    if (!mount_cart()) return;
    if (!nrio_file_matches(CART_AUTORUN, stock_updater)) {
        report("No matching stock updater.\nNo files removed.\n");
    } else {
        report("\nDelete the old uDisk installer?\nFile: cart:/autorun1.nds\n\n"
               "Stops the installer from\nstarting on cart boot.\n"
               "Keeps installed firmware.\n\nL+R+A Delete   B Back\n");
        if (nrio_udisk_confirm()) {
            if (!nrio_file_matches(CART_AUTORUN, stock_updater))
                report("File changed. Nothing removed.\n");
            else if (remove(CART_AUTORUN)) report("Could not remove updater.\n");
            else report("Old updater file removed.\nInstalled firmware unchanged.\n");
        }
    }
    nrioTool_unmount_setup_cart();
}

static const char *const custom_assets[] = {
    "INDEXTAB.SDB", "LASTSAVE.SDB", "SAVETYPE.SDB",
    "c_file.bmp", "desktop.bmp", "global.ini",
    "system.ank", "system.fon", "system.l2u",
};
static const char *const starter_assets[] = {
    "c_file.bmp", "desktop.bmp", "global.ini", "savetype.sdb",
};

static bool write_embedded(void *id, FILE *out)
{
    return nrio_asset_stream(*(unsigned *)id, out);
}

static bool stock_145_route(void)
{
    struct nrio_raw_info info;
    if (!nrio_srl_open(&info)) {
        report("Could not probe Slot-1 NAND.\n");
        return false;
    }

    struct nrio_boot_rom route = nrio_inspect_primary_route(info.sectors);
    if (route.kind == NRIO_BOOT_STOCK || route.kind == NRIO_BOOT_PATCHED)
        route = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info.sectors);
    uint8_t header[SECTOR_SIZE];
    /* Check the active ROM, not a stale uDisk map left behind by bypass. */
    bool stock = route.kind == NRIO_BOOT_UDISK &&
                 nrio_recovery_read(route.address / SECTOR_SIZE, 1, header) &&
                 (nrio_update_crc32(UINT32_MAX, header, sizeof(header)) ^ UINT32_MAX)
                     == UINT32_C(0x5d592e83);
    nrio_recovery_shutdown();

    if (route.kind == NRIO_BOOT_XULU)
        report("XuluMenu NAND boots boot.nds.\nNo forwarder needed.\n");
    else if (!stock)
        report("Need recognized stock uDisk\n1.45 on the active boot route.\n");
    return stock;
}

static void setup_autoboot(bool install)
{
    const unsigned asset = NRIO_ASSET_AUTOBOOT;
    struct nrio_file_id expected;
    if (!nrio_asset_info(asset, &expected.bytes, &expected.crc)) {
        report("Built-in forwarder missing.\nNo changes made.\n");
        return;
    }
    if (install && !stock_145_route()) return;
    if (!mount_cart()) return;

    struct stat st;
    int status = stat(CART_AUTORUN, &st);
    bool absent = status && errno == ENOENT;
    bool owned = !status && nrio_file_matches(CART_AUTORUN, expected);
    if (install && owned) {
        report("boot.nds autoboot installed.\n");
    } else if (install && !absent) {
        report(!status ? "autorun1.nds already exists.\nExisting file kept.\n"
                       : "Could not check autorun1.nds.\nNo files changed.\n");
    } else if (install) {
        consoleClear();
        report("Install boot.nds autoboot?\n\n"
               "Adds cart:/autorun1.nds.\n"
               "It opens cart:/boot.nds.\n"
               "Hold B for XMenu instead.\n"
               "Other autorun slots are kept\nbut this one takes priority.\n");
        if (stat(CART_BOOT, &st) || !S_ISREG(st.st_mode))
            report("\nNo boot.nds on the cart yet.\n");
        report("\nL+R+A Install   B Back\n");
        if (nrio_udisk_confirm()) {
            unsigned id = asset;
            enum nrio_file_result result = nrio_write_new_file(
                CART_AUTORUN, "cart:/nrioab.part", expected, write_embedded, &id);
            report(result == NRIO_FILE_OK ? "Installed. Boot cart normally.\n"
                   : result == NRIO_FILE_EXISTS ? "autorun1.nds appeared. Kept.\n"
                                                : "Could not install forwarder.\n");
        }
    } else if (!owned) {
        report(absent ? "No autoboot file installed.\n"
                      : "Not this build's forwarder.\nExisting file kept.\n");
    } else {
        consoleClear();
        report("Remove boot.nds autoboot?\n\n"
               "Removes cart:/autorun1.nds.\n"
               "Keeps boot.nds and other files.\n"
               "Restores uDisk's normal order.\n\n"
               "L+R+A Remove   B Back\n");
        if (nrio_udisk_confirm()) {
            if (!nrio_file_matches(CART_AUTORUN, expected) || nrio_slot1_changed())
                report("File or cart changed. Kept.\n");
            else if (remove(CART_AUTORUN)) report("Could not remove forwarder.\n");
            else report("Autoboot removed.\n");
        }
    }
    nrioTool_unmount_setup_cart();
}

bool nrioTool_prepare_xulu_boot(uint32_t *cluster)
{
    const char *folder = "sd:/nrioFiles";
    unsigned asset = NRIO_ASSET_XULU;
    struct nrio_file_id expected;
    struct stat st;
    char path[48], temp[48];
    if (!nrio_asset_info(asset, &expected.bytes, &expected.crc)) return false;
    if (mkdir(folder, 0777) && errno != EEXIST) return false;

    // A versioned name keeps an existing user-provided xBootStrap.nds intact.
    snprintf(path, sizeof(path), "%s/xulu-%08lX.nds", folder, (unsigned long)expected.crc);
    snprintf(temp, sizeof(temp), "%s/xulu-%08lX.tmp", folder, (unsigned long)expected.crc);
    if (!nrio_file_matches(path, expected) &&
        nrio_write_new_file(path, temp, expected, write_embedded, &asset) != NRIO_FILE_OK)
        return false;
    if (stat(path, &st) || !st.st_ino) return false;
    *cluster = st.st_ino;
    return true;
}

/* This is the installed stock 1.45 runtime, not the installer SRL.
   Keep it on independent storage and reuse the existing DS-mode loader. */
/* Stock 1.45 ARM9 starts at file offset 0x200. On a map mismatch,
   branch to the failure cleanup before the erase, and stop after slot 0.
   The matching-page path, map selection, save setup and reset are stock. */
_Static_assert(NRIO_UDISK_MAP_START == 0x200000, "Update the ARM7 map reselect selectors");
static bool patch_arm7_map_reselect(uint8_t *data)
{
    // ARM7 image starts at fragment offset 0xba00.
    enum { CALL = 0xc4f8, CAVE = 0x10e60 };
    static const uint32_t original_call = 0xebfffe0b;
    static const uint32_t reselect_call = 0xeb001258;
    // Assembled from arm9/diagnostics/xmenu-arm7-reselect.s.
    // Its selectors must use the same physical address as the map preflight.
    static const uint32_t reselect[] = {
        0xe92d4010, 0xebffebb0, 0xe3a000c1, 0xe3a01407,
        0xe3a02000, 0xebffebac, 0xe3a000c1, 0xe3a01682,
        0xe3a02000, 0xebffeba8, 0xe3a000c1, 0xe3a01409,
        0xe3a02000, 0xebffeba4, 0xe8bd8010,
    };
    static const uint8_t zero_cave[sizeof(reselect)] = {0};
    if (memcmp(data + CALL, &original_call, sizeof(original_call)) ||
        memcmp(data + CAVE, zero_cave, sizeof(zero_cave))) return false;
    memcpy(data + CALL, &reselect_call, sizeof(reselect_call));
    memcpy(data + CAVE, reselect, sizeof(reselect));
    return true;
}

static bool patch_existing_map_only(uint8_t *data)
{
    // Skip programming the first slot and searching for another slot.
    static const struct {
        unsigned offset;
        uint8_t stock[4], patched[4];
    } changes[] = {
        {0xa88, {0xd7, 0xff, 0xff, 0xeb}, {0x0c, 0, 0, 0xea}},
        {0xcac, {0xf4, 0xff, 0xff, 0x1a}, {0x3c, 0, 0, 0x1a}},
    };
    for (unsigned i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        uint8_t *where = data + changes[i].offset;
        if (memcmp(where, changes[i].stock, 4)) return false;
        memcpy(where, changes[i].patched, 4);
    }
    return true;
}

static bool stream_stock_runtime(void *context, FILE *out)
{
    (void)context;
    enum { FRAGMENT = 0x20000, ARM7_FRAGMENT = NRIO_ASSET_UDISK_0 + 4 };
    uint8_t *data = malloc(FRAGMENT);
    if (!data) return false;
    bool ok = true;
    for (unsigned i = NRIO_ASSET_UDISK_0; ok && i < NRIO_ASSET_UDISK_CHUNKS; ++i) {
        if (i == NRIO_ASSET_UDISK_0 || i == ARM7_FRAGMENT) {
            ok = nrio_asset_expand(i, data, FRAGMENT) &&
                 (i == NRIO_ASSET_UDISK_0 ? patch_existing_map_only(data) :
                                            patch_arm7_map_reselect(data)) &&
                 fwrite(data, 1, FRAGMENT, out) == FRAGMENT;
        } else {
            ok = nrio_asset_stream(i, out);
        }
    }
    free(data);
    return ok;
}

enum { XMENU_MAP_PAGE = 2048 };
struct xmenu_fat_map {
    const DISC_INTERFACE *io;
    uint8_t *page;
    unsigned entries;
    uint32_t failed_lba;
    const char *failure;
};

static bool xmenu_read_fat(void *ctx, uint32_t lba, uint8_t data[512])
{
    struct xmenu_fat_map *map = ctx;
    if (map->io->readSectors(lba, 1, data)) return true;
    map->failed_lba = lba;
    map->failure = "FAT sector read failed.";
    return false;
}

static bool xmenu_visit_cluster(void *ctx, uint32_t sector, uint32_t sectors)
{
    struct xmenu_fat_map *map = ctx;
    // uDisk includes the entire last cluster, then zero-pads its NAND page.
    for (uint32_t i = 0; i < sectors; i += NRIO_LAUNCH_CHUNK / SECTOR_SIZE) {
        uint32_t address;
        if (map->entries >= XMENU_MAP_PAGE / 4)
            map->failure = "XMenu map page is full.";
        else if (!nrioTool_lookup_cart_sector(sector + i, &address))
            map->failure = "No stable NAND address.";
        else if (address % NRIO_LAUNCH_CHUNK)
            map->failure = "NAND address not 16 KiB aligned.";
        if (map->failure) {
            map->failed_lba = sector + i;
            return false;
        }
        for (unsigned j = 0; j < 4; ++j)
            map->page[map->entries * 4 + j] = address >> (8 * j);
        ++map->entries;
    }
    return true;
}

// A null return means the FAT chain and every physical address checked out.
static const char *xmenu_build_fat_map(size_t size, uint8_t page[XMENU_MAP_PAGE])
{
    struct stat st;
    struct nrio_launch_chain chain;
    const DISC_INTERFACE *io = nrioTool_mounted_cart_sectors();
    if (!io) return "Cart FAT is not mounted.";
    if (stat("cart:/xmenu.dat", &st) || !S_ISREG(st.st_mode) ||
        !st.st_ino || (uintmax_t)st.st_size != size)
        return "Cannot locate XMenu FAT cluster.";
    struct xmenu_fat_map map = {.io = io, .page = page};
    const enum nrio_launch_chain_result result = nrio_walk_launch_chain(
        xmenu_read_fat, NULL, xmenu_visit_cluster, &map, st.st_ino, size, &chain);
    if (map.failure) {
        static char message[80];
        snprintf(message, sizeof(message), "%s\nFAT LBA %08lX, entry %u",
                 map.failure, (unsigned long)map.failed_lba, map.entries);
        return message;
    }
    if (result == NRIO_LAUNCH_CHAIN_OK) return NULL;
    if (result == NRIO_LAUNCH_CHAIN_LAYOUT) return "FAT layout is unsupported.";
    return "Invalid XMenu FAT cluster chain.";
}

/* Leave DTCM stack space for the nested libfat and Slot-1 read calls. */
struct xmenu_compare_workspace {
    uint32_t fingerprints[128];
    uint8_t map[XMENU_MAP_PAGE] __attribute__((aligned(4)));
    uint8_t expected[XMENU_MAP_PAGE];
    uint8_t buffer[NRIO_SRL_MAP_BLOCK] __attribute__((aligned(4)));
};

/* Compare the candidate found at the first stock slot without letting
   uDisk select or rewrite any slot. Compare file contents, not FAT ownership. */
void nrioTool_compare_xmenu_map(void)
{
    enum { CHUNK = NRIO_SRL_MAP_BLOCK };
    struct xmenu_compare_workspace *work = calloc(1, sizeof(*work));
    if (!work) {
        puts("Not enough memory.");
        return;
    }

    uint8_t *const buffer = work->buffer;
    const unsigned max_chunks = sizeof(work->fingerprints) / sizeof(work->fingerprints[0]);
    if (!nrioTool_mount_report_cart()) {
        puts("Could not mount cart read-only.");
        goto done;
    }

    unsigned chunks = 0;
    size_t bytes = 0;
    uint32_t file_crc = crc32(0, Z_NULL, 0);
    bool file_ok = false;
    FILE *file = fopen("cart:/xmenu.dat", "rb");
    if (file) {
        while (nrio_slot1_allowed() && chunks < max_chunks) {
            size_t n = fread(buffer, 1, CHUNK, file);
            if (!n) break;
            work->fingerprints[chunks++] = crc32(0, buffer, n);
            file_crc = crc32(file_crc, buffer, n);
            bytes += n;
            if (n < CHUNK) break;
        }
        file_ok = bytes && fgetc(file) == EOF && !ferror(file) && nrio_slot1_allowed();
        fclose(file);
    }
    if (file_ok) {
        struct nrio_file_id extra;
        if (nrio_file_identify("cart:/xmenu.nds", CHUNK * max_chunks, &extra))
            puts(extra.bytes == bytes && extra.crc == file_crc ?
                 "xmenu.nds matches xmenu.dat." : "xmenu.nds differs from .dat.");
        printf("xmenu.dat CRC %08lX\n", (unsigned long)file_crc);
    }
    const char *fat_map_error = file_ok ? xmenu_build_fat_map(bytes, work->expected) : NULL;
    nrioTool_unmount_setup_cart();
    if (!file_ok) {
        puts("Could not read xmenu.dat\nor it exceeds 2 MiB.");
        goto done;
    }

    struct nrio_raw_info info;
    if (!nrio_slot1_allowed() || !nrio_srl_open(&info)) {
        puts("Could not open raw NAND.");
        goto done;
    }
    const uint32_t pages = nrio_recovery_pages_per_block();
    const uint32_t minimum = pages == 128 ? 0x1000000 : 0x800000;
    if ((pages != 64 && pages != 128) || info.sectors < (NRIO_UDISK_MAP_START / SECTOR_SIZE) + XMENU_MAP_PAGE / SECTOR_SIZE ||
        !nrio_recovery_read(NRIO_UDISK_MAP_START / SECTOR_SIZE, XMENU_MAP_PAGE / SECTOR_SIZE, work->map)) {
        puts("Could not read map at 200000.");
        nrio_recovery_shutdown();
        goto done;
    }
    if (fat_map_error) puts(fat_map_error);
    else if (!memcmp(work->map, work->expected, sizeof(work->map))) {
        puts("FAT map matches exactly.");
    } else {
        unsigned i = 0;
        while (i < sizeof(work->map) && work->map[i] == work->expected[i]) ++i;
        printf("FAT map differs at word %u.\n", i / 4);
    }
    unsigned matched = 0;
    for (; matched < chunks && nrio_slot1_allowed(); ++matched) {
        const uint8_t *word = work->map + matched * 4;
        const uint32_t address = word[0] | (uint32_t)word[1] << 8 |
                                 (uint32_t)word[2] << 16 | (uint32_t)word[3] << 24;
        if (address < minimum || address % CHUNK || info.sectors < CHUNK / SECTOR_SIZE ||
            address / SECTOR_SIZE > info.sectors - CHUNK / SECTOR_SIZE) {
            printf("Invalid entry %u: %08lX\n", matched, (unsigned long)address);
            break;
        }
        const size_t left = bytes - matched * CHUNK;
        const unsigned n = left < CHUNK ? left : CHUNK;
        if (!nrio_recovery_read(address / SECTOR_SIZE, (n + SECTOR_SIZE - 1) / SECTOR_SIZE, buffer)) {
            printf("Read failed @ %08lX\n", (unsigned long)address);
            break;
        }
        if (crc32(0, buffer, n) != work->fingerprints[matched]) {
            printf("Mismatch at chunk %u\nNAND @ %08lX\n", matched, (unsigned long)address);
            break;
        }
    }
    nrio_recovery_shutdown();
    printf("Map 200000: %u/%u chunks match.\n", matched, chunks);
    if (matched == chunks) puts("File data matches by CRC.\nNo map was selected.");

done:
    free(work);
}

const char *nrioTool_prepare_xmenu_via_udisk(uint32_t *cluster)
{
    struct nrio_raw_info info;
    if (!nrio_srl_open(&info)) return "Could not probe Slot-1 NAND.";
    nrio_recovery_shutdown();
    if (nrioTool_check_cart_filesystem() != NRIO_CART_FS_READY || !nrioTool_mount_report_cart())
        return "Need a readable N-Card FAT map.";

    const char *error = NULL;
    struct stat st;
    const char *const autoruns[] = {"cart:/autorun1.nds", "cart:/autorun2.nds", "cart:/autorun3.nds"};
    for (unsigned i = 0; i < sizeof(autoruns) / sizeof(autoruns[0]); ++i) {
        if (!stat(autoruns[i], &st)) {
            error = "An autorun file takes priority.\nMove it aside to boot XMenu.";
            break;
        }
        if (errno != ENOENT) {
            error = "Could not check cart autoruns.";
            break;
        }
    }
    if (!error && (stat("cart:/xmenu.dat", &st) || !S_ISREG(st.st_mode) ||
                   st.st_size < SECTOR_SIZE))
        error = "Need XMenu as cart:/xmenu.dat.";
    struct xmenu_compare_workspace *work = NULL;
    if (!error) {
        struct nrio_file_id id;
        size_t stock_bytes;
        uint32_t stock_crc;
        if (!nrio_asset_info(NRIO_ASSET_XMENU, &stock_bytes, &stock_crc) ||
            !nrio_file_identify("cart:/xmenu.dat", 0x200000, &id) ||
            id.bytes != stock_bytes ||
            id.crc != stock_crc) {
            error = "Need stock xmenu.dat.";
        } else if (!(work = calloc(1, sizeof(*work)))) {
            error = "Not enough memory.";
        } else {
            error = xmenu_build_fat_map(id.bytes, work->expected);
        }
    }
    nrioTool_unmount_setup_cart();
    if (!error) {
        if (!nrio_slot1_allowed() || !nrio_srl_open(&info)) {
            error = "Could not reopen raw NAND.";
        } else {
            if (!nrio_recovery_read(NRIO_UDISK_MAP_START / SECTOR_SIZE,
                                    XMENU_MAP_PAGE / SECTOR_SIZE, work->map) ||
                memcmp(work->map, work->expected, XMENU_MAP_PAGE))
                error = "Existing XMenu map differs.\nBoot cart from DSi Menu once,\nthen retry here.";
            nrio_recovery_shutdown();
        }
    }
    free(work);
    if (error) return error;

    struct nrio_file_id expected = {0};
    for (unsigned i = NRIO_ASSET_UDISK_0; i < NRIO_ASSET_UDISK_CHUNKS; ++i) {
        size_t length;
        uint32_t crc;
        if (!nrio_asset_info(i, &length, &crc) || length != 0x20000)
            return "Stock uDisk runtime is missing.";
        expected.bytes += length;
        expected.crc = crc32_combine(expected.crc, crc, length);
    }

    if (expected.crc != 0x3dbef02e) return "Unknown stock uDisk runtime.";
    // CRC of the exact stock image with the two guarded patches above.
    expected.crc = 0x4322bf99;
    const char *folder = "sd:/nrioFiles";
    char path[48], temp[48];
    if (mkdir(folder, 0777) && errno != EEXIST)
        return "Could not open SD nrioFiles.";
    snprintf(path, sizeof(path), "%s/udisk-map-%08lX.nds", folder, (unsigned long)expected.crc);
    snprintf(temp, sizeof(temp), "%s/udisk-map-%08lX.tmp", folder, (unsigned long)expected.crc);
    if (!nrio_file_matches(path, expected) &&
        nrio_write_new_file(path, temp, expected, stream_stock_runtime, NULL) != NRIO_FILE_OK)
        return "Could not stage stock uDisk on SD.";
    if (stat(path, &st) || !S_ISREG(st.st_mode) || !st.st_ino)
        return "Could not locate stock uDisk on SD.";
    *cluster = st.st_ino;
    return NULL;
}

static bool custom_set_present(const char *root, struct nrio_file_id *xmenu,
                                struct nrio_file_id ids[])
{
    if (!root) return false;
    char source[80];
    snprintf(source, sizeof(source), "%s/xmenu.dat", root);
    if (!nrio_file_identify(source, 0x200000, xmenu)) return false;
    for (unsigned i = 0; i < sizeof(custom_assets) / sizeof(*custom_assets); ++i) {
        snprintf(source, sizeof(source), "%s/DSYSTEM/%s", root, custom_assets[i]);
        if (!nrio_file_identify(source, 0x200000, ids + i)) return false;
    }
    return true;
}

static bool starter_set_present(struct nrio_file_id *xmenu, struct nrio_file_id ids[])
{
    if (!nrio_asset_info(NRIO_ASSET_XMENU, &xmenu->bytes, &xmenu->crc)) return false;
    for (unsigned i = 0; i < sizeof(starter_assets) / sizeof(*starter_assets); ++i)
        if (!nrio_asset_info(NRIO_ASSET_C_FILE + i, &ids[i].bytes, &ids[i].crc)) return false;
    return true;
}

static enum nrio_file_result copy_from(const char *root, const char *file,
                                       const char *destination, const char *temporary,
                                       unsigned id, struct nrio_file_id expected)
{
    if (!root) return nrio_write_new_file(destination, temporary, expected, write_embedded, &id);
    char source[80];
    snprintf(source, sizeof(source), "%s/%s", root, file);
    struct stat st;
    if (!stat(destination, &st)) return NRIO_FILE_EXISTS;
    return nrio_copy_new_file(source, destination, temporary, expected);
}

static void copy_menu(const char *root, bool force_stock)
{
    struct nrio_file_id xmenu, ids[sizeof(custom_assets) / sizeof(*custom_assets)];
    const bool custom = !force_stock && custom_set_present(root, &xmenu, ids);
    if (!custom && !starter_set_present(&xmenu, ids)) {
        report("Built-in XMenu set missing.\nUse the complete nrioTool ROM.\n");
        return;
    }
    if (!mount_cart()) return;
    report(custom ? "\nCopy complete custom XMenu set?\n" : "\nCopy built-in XMenu starter?\n");
    if (force_stock) report("Known Xulu wrapper is backed up.\n");
    report("Other files are kept.\nL+R+A Copy   B Back\n");
    if (!nrio_udisk_confirm()) goto unmount;

    consoleClear();
    if (mkdir("cart:/DSYSTEM", 0777) && errno != EEXIST) {
        report("Could not make DSYSTEM on cart.\n");
        goto unmount;
    }

    unsigned count = custom ? sizeof(custom_assets) / sizeof(*custom_assets)
                            : sizeof(starter_assets) / sizeof(*starter_assets);
    for (unsigned i = 0; i < count; ++i) {
        const char *name = custom ? custom_assets[i] : starter_assets[i];
        char source[48], destination[56];
        snprintf(source, sizeof(source), "DSYSTEM/%s", name);
        snprintf(destination, sizeof(destination), "cart:/%s", source);
        enum nrio_file_result result = copy_from(custom ? root : NULL, source, destination,
                              "cart:/DSYSTEM/nrio.part", NRIO_ASSET_C_FILE + i, ids[i]);
        if (result == NRIO_FILE_OK) report("Copied %s\n", name);
        else if (result == NRIO_FILE_EXISTS) report("Kept %s\n", name);
        else {
            report("Could not copy %s\n", name);
            goto unmount;
        }
    }
    if (force_stock) {
        struct nrio_file_id launcher;
        if (!nrio_asset_info(NRIO_ASSET_XULU, &launcher.bytes, &launcher.crc)) goto unmount;
        switch (nrio_restore_stock_menu("cart:", launcher, xmenu, write_embedded, NRIO_ASSET_XMENU)) {
        case NRIO_XULU_OK:
            report("Stock XMenu ready.\nOld file kept as xulu-old.nds\nif it was the legacy wrapper.\n");
            break;
        case NRIO_XULU_ALREADY: report("Stock XMenu already present.\n"); break;
        case NRIO_XULU_UNCHANGED: report("Custom xmenu.dat kept.\n"); break;
        case NRIO_XULU_ALIAS_CONFLICT: report("Backup or staging name in use.\nActive menu not changed.\n"); break;
        case NRIO_XULU_RESTORE_FAILED: report("Could not restore xmenu.dat.\nOld file is xulu-old.nds.\n"); break;
        default: report("Could not set up stock XMenu.\n"); break;
        }
    } else {
        enum nrio_file_result result = copy_from(custom ? root : NULL, "xmenu.dat", "cart:/xmenu.dat",
                                                 "cart:/nrxm.part", NRIO_ASSET_XMENU, xmenu);
        if (result == NRIO_FILE_OK) report("XMenu files ready.\n");
        else if (result == NRIO_FILE_EXISTS) report("Kept existing xmenu.dat.\n");
        else report("Could not copy xmenu.dat.\n");
    }

unmount:
    nrioTool_unmount_setup_cart();
}

bool nrio_udisk_confirm(void)
{
    for (;;) {
        swiWaitForVBlank();
        if (nrio_slot1_changed()) return false;
        scanKeys();
        if (keysDown() & KEY_B) return false;
        if ((keysDown() & KEY_A) &&
            (keysHeld() & (KEY_L | KEY_R)) == (KEY_L | KEY_R)) return true;
    }
}

void nrio_udisk_wait_back(void)
{
    puts("\nA or B Back");
    do {
        swiWaitForVBlank();
        scanKeys();
    } while (!(keysDown() & (KEY_A | KEY_B)));
}

void nrioTool_udisk_setup(enum nrio_udisk_setup_action action, const char *root)
{
    if (root) {
        char path[64];
        mkdir(root, 0777);
        snprintf(path, sizeof(path), "%s/UDISK-SETUP.TXT", root);
        log_file = fopen(path, "a");
    }
    consoleClear();
    report("\nuDisk setup\n");
    switch (action) {
        case NRIO_UDISK_COPY_MENU: copy_menu(root, false); break;
        case NRIO_UDISK_STOCK_MENU: copy_menu(NULL, true); break;
        case NRIO_UDISK_REMOVE_UPDATER: remove_updater(); break;
        case NRIO_UDISK_INSTALL_AUTOBOOT: setup_autoboot(true); break;
        case NRIO_UDISK_REMOVE_AUTOBOOT: setup_autoboot(false); break;
    }
    close_log();
    nrio_udisk_wait_back();
}
