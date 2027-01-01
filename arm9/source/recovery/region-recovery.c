#include "recovery_nand/geometry.h"
#include <nds.h>
#include <errno.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "region-recovery.h"
#include "recovery-ui.h"
#include "ui/layout-help.h"
#include "session-undo.h"
#include "udisk/updater.h"
#include "udisk/menu/udisk-upgrade-check.h"
#include "common/assets/bundle-assets.h"
#include "diagnostics/boot-identity.h"

enum { SECTOR = 512, PAGE = 2048, SPARE = 64, MAP_BYTES = 0x4000,
       SAFE_LIMIT = 0x40000, UDISK_BYTES = 0xc0000 };

static FILE *region_log;

static void region_report(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    if (region_log) {
        va_start(args, format);
        vfprintf(region_log, format, args);
        va_end(args);
    }
}

static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool read_mapping(uint32_t table, uint32_t offset, uint32_t *address)
{
    uint8_t data[SECTOR];
    uint32_t entry = offset / MAP_BYTES * 4;
    if (entry >= NRIO_RAW_TABLE_BYTES ||
        !nrio_recovery_read(table / SECTOR + entry / SECTOR, 1, data))
        return false;
    *address = word(data + entry % SECTOR);
    return true;
}

static bool full_map_entry(uint32_t address, uint32_t sectors)
{
    return address >= MAP_BYTES && address % MAP_BYTES == 0 &&
           sectors >= MAP_BYTES / SECTOR && address / SECTOR <= sectors - MAP_BYTES / SECTOR;
}

static bool compact(const uint8_t *sector)
{
    return word(sector) == 0xea00002e && word(sector + 0x0c) == 0x23232323 &&
           !sector[0x12] && word(sector + 0x84) == SECTOR &&
           nrio_safe_mode_crc16(sector, 0x15e) == (sector[0x15e] | sector[0x15f] << 8);
}

struct boot_payload_range {
    const char *label;
    uint32_t header_crc, bytes, image_crc;
};

/* Sourced from the USB images in Apache Thunder's published XuluMenu
   releases. Check the whole declared ROM, not optional erased padding. */
static const struct boot_payload_range xulu_releases[] = {
    {"XuluMenu 1.3",   0x0ac69a9d, 0xf7840, 0x1ee75518},
    {"XuluMenu 1.4",   0xc80f49be, 0xf7840, 0x2b3455a3},
    {"XuluMenu 1.4.1", 0x4387aaeb, 0xf1c40, 0xbb8618fb},
};
static const struct boot_payload_range stock_payload = {"stock uDisk 1.45", 0x5d592e83,
                                                        UDISK_BYTES, 0x3dbef02e};
static const struct boot_payload_range fire16_payload = {"Fire Link stock uDisk", 0x5d592e83,
                                                         UDISK_BYTES, 0x8502974b};

static const struct boot_payload_range *bypass_source_payload(const struct nrio_raw_info *info,
                                                               const uint8_t *table, bool allow_capture_padding);

static bool verify_archive_source(const struct nrio_raw_info *info,
                                   const struct nrio_udisk_archive *archive, bool local, const uint8_t *map,
                                   uint8_t *snapshot);

struct verified_source {
    bool sunny, compact_primary, preserve_map, linker, legacy_fat, manual;
    uint32_t boot_crc;
    uint32_t map_crc;
    uint32_t short_bytes, expanded_crc, legacy_extent;
    struct nrio_boot_rom primary;
    uint32_t primary_map[SAFE_LIMIT / MAP_BYTES];
    const uint8_t *table;
    const struct boot_payload_range *payload;
    bool local_disk;
    const struct nrio_udisk_archive *archive;
};

/* A verified hidden image is safe to replace only while the same
   primary recovery route still maps entirely below the secondary table. */
static bool same_primary_route(const struct verified_source *source, uint32_t sectors)
{
    struct nrio_boot_rom current = nrio_inspect_boot(NRIO_RAW_PRIMARY_TABLE, sectors);
    const struct nrio_boot_rom *old = &source->primary;
    if (current.kind != old->kind || current.address != old->address ||
        current.arm7_address != old->arm7_address || current.size != old->size ||
        current.handoff != old->handoff || current.size > SAFE_LIMIT) return false;
    for (uint32_t offset = 0; offset < current.size; offset += MAP_BYTES) {
        uint32_t address;
        if (!read_mapping(NRIO_RAW_PRIMARY_TABLE, offset, &address) ||
            address != source->primary_map[offset / MAP_BYTES]) return false;
    }
    return true;
}

static const struct boot_payload_range *known_xulu_header(const uint8_t *header)
{
    uint32_t crc = nrio_update_crc32(UINT32_MAX, header, SECTOR) ^ UINT32_MAX;
    for (unsigned i = 0; i < sizeof(xulu_releases) / sizeof(*xulu_releases); ++i)
        if (crc == xulu_releases[i].header_crc && word(header + 0x80) == xulu_releases[i].bytes)
            return xulu_releases + i;
    return NULL;
}

static bool section_valid(const uint8_t *header, uint32_t size, unsigned field)
{
    uint32_t start = word(header + field), length = word(header + field + 12);
    return start >= SECTOR && start < size && length && length <= size - start;
}

static uint32_t safe_mode_payload_word(const uint8_t *stub, uint32_t dest, uint32_t bytes)
{
    if (dest == 0x03800000 && bytes == 0x38)
        return nrio_safe_mode_handoff(stub);
    if (dest != 0x02380000 || bytes != SECTOR) return 0;
    if (nrio_safe_mode_crc16(stub, 0x6c) == 0x1a2d) {
        // Only the tested DSi relocation sector can advertise both signals.
        // Stock spare records must still identify one specific handoff.
        if ((nrio_update_crc32(UINT32_MAX, stub, SECTOR) ^ UINT32_MAX) == 0xa5c1aebeu)
            return NRIO_HANDOFF_DUAL;
        return nrio_safe_mode_handoff(stub + 0x6c);
    }
    if (nrio_safe_mode_crc16(stub, 0x3c) == 0x2382 &&
        word(stub + 0x74) == 0x38 && word(stub + 0x78) == 0x03800000)
        return nrio_safe_mode_handoff(stub + 0x3c);
    return 0;
}

struct nrio_boot_rom nrio_inspect_boot(uint32_t table, uint32_t sectors)
{
    uint8_t data[SECTOR];
    struct nrio_boot_rom rom = {.kind = NRIO_BOOT_READ_ERROR};
    if (!nrio_recovery_read(table / SECTOR - 1, 1, data)) return rom;
    if (!memcmp(data + SECTOR - 4, "QAFE", 4)) {
        rom.kind = NRIO_BOOT_SKIPPED;
        return rom;
    }
    if (!read_mapping(table, 0, &rom.address)) return rom;
    if (rom.address == UINT32_MAX) {
        rom.address = 0;
        rom.kind = NRIO_BOOT_ERASED;
        return rom;
    }
    if (!full_map_entry(rom.address, sectors)) {
        rom.kind = NRIO_BOOT_UNKNOWN;
        return rom;
    }
    if (!nrio_recovery_read(rom.address / SECTOR, 1, data)) return rom;
    rom.kind = NRIO_BOOT_UNKNOWN;
    if (!compact(data)) return rom;
    rom.size = word(data + 0x80);
    if (!section_valid(data, rom.size, 0x20) || !section_valid(data, rom.size, 0x30)) return rom;
    uint32_t src = word(data + 0x30), entry = word(data + 0x34);
    uint32_t dest = word(data + 0x38), length = word(data + 0x3c), mapped;
    if (src % SECTOR || !read_mapping(table, src, &mapped)) return rom;
    if (!full_map_entry(mapped, sectors)) return rom;
    rom.arm7_address = mapped + src % MAP_BYTES;
    bool stock = entry == dest && dest == 0x03800000 && length == 0x38;
    bool patched = entry == dest && dest == 0x02380000 && length == SECTOR;
    bool xulu = known_xulu_header(data) != NULL;
    bool udisk = rom.size == 0x92240 && src == 0x8ba00 && length == 0x5e00;
    if (!nrio_recovery_read(rom.arm7_address / SECTOR, 1, data)) {
        rom.kind = NRIO_BOOT_READ_ERROR;
        return rom;
    }
    if (stock || patched) {
        rom.handoff = safe_mode_payload_word(data, dest, length);
        if (rom.handoff) rom.kind = stock ? NRIO_BOOT_STOCK : NRIO_BOOT_PATCHED;
    } else {
        rom.kind = xulu ? NRIO_BOOT_XULU : udisk ? NRIO_BOOT_UDISK : NRIO_BOOT_COMPACT;
    }
    return rom;
}

/* Fingerprint the executable separately from the ARM7 patch and banner,
   so a hardware report can distinguish safe-mode revisions. Read only. */
bool nrio_safe_mode_identity(uint32_t sectors, const struct nrio_boot_rom *rom,
                             struct nrio_safe_mode_identity *result)
{
    uint8_t sector[SECTOR];
    if (!rom || !result || rom->address < 0x18000 || rom->address >= SAFE_LIMIT ||
        !full_map_entry(rom->address, sectors) ||
        !nrio_recovery_read(rom->address / SECTOR, 1, sector)) return false;
    const uint32_t size = word(sector + 0x80);
    const bool standard = (rom->kind == NRIO_BOOT_STOCK || rom->kind == NRIO_BOOT_PATCHED) &&
                          size == rom->size && size <= SAFE_LIMIT && compact(sector);
    /* The archived 4 Gbit Fire Link header has a stale CRC16 and declares
       8.5 MiB. Recognize that exact header for diagnostics only. Never
       classify it as a writable safe-mode layout. */
    uint32_t header_crc = nrio_update_crc32(UINT32_MAX, sector, SECTOR) ^ UINT32_MAX;
    const bool legacy = rom->kind == NRIO_BOOT_UNKNOWN && header_crc == 0x030a976d;
    // Check Cart can inventory a bounded compact ARM9 without knowing its ARM7 revision.
    const bool modified = rom->kind == NRIO_BOOT_COMPACT && compact(sector) &&
        size == rom->size && size <= SAFE_LIMIT && section_valid(sector, size, 0x30);
    if ((!standard && !legacy && !modified) || !section_valid(sector, size, 0x20)) return false;
    uint32_t start = word(sector + 0x20), left = word(sector + 0x2c), offset = start;
    if (start % SECTOR || start >= SAFE_LIMIT || left > SAFE_LIMIT - start) return false;
    uint32_t crc = UINT32_MAX, address;
    struct nrio_safe_mode_identity identity = {0};
    enum { DESC_BYTES = 18, CARRY_BYTES = DESC_BYTES - 1 };
    uint8_t stream[CARRY_BYTES + SECTOR];
    unsigned carry = 0;
    while (left) {
        if ((offset == start || offset % MAP_BYTES == 0) &&
            (!read_mapping(NRIO_RAW_PRIMARY_TABLE, offset, &address) ||
             !full_map_entry(address, sectors) || address < 0x18000 || address >= SAFE_LIMIT))
            return false;
        if (!nrio_recovery_read((address + offset % MAP_BYTES) / SECTOR, 1, sector))
            return false;
        const uint32_t used = left < SECTOR ? left : SECTOR;
        crc = nrio_update_crc32(crc, sector, used);
        memcpy(stream + carry, sector, used);
        const unsigned available = carry + used;
        for (unsigned i = 0; i + DESC_BYTES <= available; ++i) {
            uint16_t pid;
            if (stream[i] != DESC_BYTES || !nrio_safe_usb_pid(stream + i, &pid)) continue;
            if (!identity.usb_descriptors) identity.usb_pid = pid;
            else if (pid != identity.usb_pid) {
                identity.usb_pid_mismatch = true;
                identity.other_pid = pid;
            }
            ++identity.usb_descriptors;
        }
        carry = available < CARRY_BYTES ? available : CARRY_BYTES;
        memmove(stream, stream + available - carry, carry);
        left -= used;
        offset += used;
    }
    identity.arm9_crc = crc ^ UINT32_MAX;
    *result = identity;
    return true;
}

const char *nrio_boot_kind_name(enum nrio_boot_kind kind)
{
    static const char *const names[] = {
        "Read failed", "Skipped (QAFE)", "Unknown layout", "Stock safe mode",
        "Patched safe mode", "uDisk 1.45 layout", "Other compact ROM", "First map entry erased",
        "Hidden XuluMenu header", "Direct boot DS ROM",
    };
    return names[kind];
}

static uint8_t *load_file(const char *root, const char *name, size_t max, size_t *length)
{
    char path[56];
    snprintf(path, sizeof(path), "%s/%s", root, name);
    FILE *file = fopen(path, "rb");
    if (!file) {
        region_report("Could not open %s\n", name);
        return NULL;
    }
    uint8_t *data = NULL;
    if (!fseek(file, 0, SEEK_END)) {
        long size = ftell(file);
        if (size >= SECTOR && (unsigned long)size <= max && !fseek(file, 0, SEEK_SET)) {
            data = malloc(size);
            if (data && fread(data, 1, size, file) == (size_t)size && fgetc(file) == EOF && !ferror(file)) {
                *length = size;
                fclose(file);
                return data;
            }
        }
    }
    free(data);
    fclose(file);
    region_report("Invalid or unreadable %s\n", name);
    return NULL;
}

static bool blank(const uint8_t *data, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        if (data[i] != 0xff) return false;
    return true;
}

static int compare_patch(const void *left, const void *right)
{
    uint32_t a = ((const struct nrio_sector_patch *)left)->lba;
    uint32_t b = ((const struct nrio_sector_patch *)right)->lba;
    return (a > b) - (a < b);
}

static bool make_backup_dir(const char *root, char directory[48])
{
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(directory, 48, "%s/region-%03u", root, i);
        if (mkdir(directory, 0777) == 0) return true;
        if (errno != EEXIST) break;
    }
    return false;
}

static uint32_t batch_limit(const struct nrio_sector_patch *patches, uint32_t count,
                            uint32_t start, uint32_t lba, uint32_t block_sectors)
{
    while (start < count && patches[start].lba >= lba &&
           patches[start].lba < lba + block_sectors) ++start;
    return start;
}

void nrio_format_write_error(char *message, size_t size, const struct nrio_raw_write_error *error)
{
    if (error->stage == NRIO_RAW_WRITE_VERIFY_DATA && error->detail) {
        uint32_t offset = NRIO_RAW_SNAPSHOT_OFFSET(error->detail);
        bool spare = offset >= PAGE;
        snprintf(message, size, "Stage 6 verify, page 0x%lX\n"
                 "%s byte +0x%lX\nExpected %02lX, read %02lX.\n",
                 (unsigned long)error->page, spare ? "Spare" : "Main",
                 (unsigned long)(spare ? offset - PAGE : offset),
                 (unsigned long)NRIO_RAW_SNAPSHOT_SAVED(error->detail),
                 (unsigned long)NRIO_RAW_SNAPSHOT_LIVE(error->detail));
    } else if (error->stage == NRIO_RAW_WRITE_SNAPSHOT_READBACK) {
        uint32_t offset = NRIO_RAW_SNAPSHOT_OFFSET(error->detail);
        bool spare = offset >= PAGE;
        snprintf(message, size, "Snapshot changed at page 0x%lX\n"
                 "%s byte +0x%lX\nSaved %02lX, read %02lX.\n",
                 (unsigned long)error->page, spare ? "Spare" : "Main",
                 (unsigned long)(spare ? offset - PAGE : offset),
                 (unsigned long)NRIO_RAW_SNAPSHOT_SAVED(error->detail),
                 (unsigned long)NRIO_RAW_SNAPSHOT_LIVE(error->detail));
    } else {
        snprintf(message, size, "Stopped at stage %lu, page %lX,\ndetail %lX.\n",
                 (unsigned long)error->stage, (unsigned long)error->page, (unsigned long)error->detail);
    }
}

static void report_region_write_error(void)
{
    struct nrio_raw_write_error error;
    char message[128];
    nrio_recovery_get_write_error(&error);
    nrio_format_write_error(message, sizeof(message), &error);
    region_report("%s", message);
}

static void report_boot_tail_hint(void)
{
    struct nrio_raw_write_error error;
    nrio_recovery_get_write_error(&error);
    if (error.stage == NRIO_RAW_WRITE_SNAPSHOT_READBACK &&
        error.page == NRIO_RAW_BOOT_TAIL_PAGE && NRIO_RAW_SNAPSHOT_OFFSET(error.detail) < PAGE) {
        region_report("No NAND changes made.\n"
                      "Try Repair boot padding in\nAdvanced NAND tools.\n");
    }
}

enum { MAX_CUSTOM_CHUNKS = 8, MAX_CUSTOM_BYTES = MAX_CUSTOM_CHUNKS * UDISK_ALLOCATION_BYTES };

static bool read_upgrade_sector(void *unused, uint32_t lba, uint8_t sector[512])
{
    (void)unused;
    return nrio_recovery_read(lba, 1, sector);
}

// Managed installs and returns to stock use the six-allocation secondary route.
// An archive label or a compact header alone cannot qualify the cart.
/* The captured Sunny Flash uses a full ARM7 and an extended secondary
   table. This diagnostic alone never authorizes a write. A failed earlier update
   may leave only part of the stock payload, even with intact boot maps. */
static bool sunny_review(const struct nrio_raw_info *info, struct nrio_boot_rom primary)
{
    if (primary.kind != NRIO_BOOT_COMPACT || primary.address != 0x20000 ||
        primary.size != 0x17640 || primary.arm7_address != 0x34800)
        return false;

    static const uint32_t stock[] = {
        0x64a13efd, 0x204f9229, 0xd641bc7e, 0xda57ef03, 0xc3f8daab, 0x154803cc
    };
    static const struct { uint32_t address, bytes, crc; } checks[] = {
        {NRIO_RAW_PRIMARY_TABLE, SECTOR, 0x7ed67125},
        {0x20000, 0x20000, 0x8ae74be1},
        {NRIO_RAW_SECONDARY_TABLE, UDISK_ALLOCATION_BYTES, 0xaf0a3fdb}
    };
    // Whole padded allocations for read-only identification.
    static const struct { const char *label; uint32_t chunks[6]; } versions[] = {
        {"XuluDisk 0.5.1", {0x425fad1e, 0xd531fe99, 0x754abdc4, 0xb7e21bca, 0xb26a14a9, 0x4a48f1d3}},
        {"XuluDisk 0.5.2", {0x43d5519d, 0xf232b915, 0x754abdc4, 0xb7e21bca, 0x3031c388, 0x4a48f1d3}},
        {"XuluDisk 0.5.3", {0x010f66d3, 0x80bc09f0, 0x90a528ff, 0xf8702c97, 0xfbf19a77, 0x4a48f1d3}},
        {NRIO_XULUDISK_LABEL, {0x1bd46462, 0xf03aae36, 0x50fbfb1f, 0xaa82490b, 0x7f188abd, 0x54af9c33}},
        {"XuluDisk 0.6.2", {0x63e73909, 0x0f545e14, 0xa4ca1a3c, 0x5ac3b7d3, 0x28ff5d22, 0x18c2588c}},
        {"XuluDisk 0.6.1", {0x5cf6712d, 0x13bc8b05, 0x15be938e, 0xd6896826, 0xa2fe8888, 0x2029151f}},
        {"XuluDisk 0.6", {0x257a393b, 0x53d7741b, 0xca143c84, 0x696f18ba, 0x88e04796, 0xa8ea1151}},
        {"XuluDisk 0.5.5", {0xb505a89a, 0xd624f48e, 0xf6dc3f2d, 0x06513bce, 0xb20c654f, 0x4a48f1d3}},
        {"XuluDisk 0.5.4", {0x6607283b, 0x0cfd3f5d, 0xa6942580, 0x698020c9, 0xdc0be21f, 0x561cffbe}},
    };
    unsigned candidates = (1u << (sizeof versions / sizeof *versions)) - 1;
    const char *label[] = {"Primary map", "Safe ROM + padding", "Secondary map"};
    char message[256];
    uint32_t crc;
    unsigned matched = 0, first = 0;
    nrio_disk_panel("Boot route review", "Reading maps and uDisk twice.\nNo NAND writes.", false);
    region_report("Checking Sunny Flash layout...\n");
    for (unsigned i = 0; i < 9; ++i) {
        const uint32_t address = i < 3 ? checks[i].address :
            UDISK_PAYLOAD_NAND_OFFSET + (i - 3) * UDISK_ALLOCATION_BYTES;
        const uint32_t bytes = i < 3 ? checks[i].bytes : UDISK_ALLOCATION_BYTES;
        enum nrio_boot_fingerprint_status status = nrio_boot_fingerprint(
            read_upgrade_sector, NULL, info->sectors, address, bytes, &crc);
        if (status != NRIO_BOOT_HASH_OK && status != NRIO_BOOT_HASH_ERASED &&
            status != NRIO_BOOT_HASH_ZERO) {
            snprintf(message, sizeof message, "%s at %08lX\nKeep backups. No NAND writes.",
                     status == NRIO_BOOT_HASH_UNSTABLE ? "Reads differ" : "Read failed",
                     (unsigned long)address);
            goto result;
        }
        if (region_log)
            fprintf(region_log, "%08lX  CRC %08lX\n", (unsigned long)address, (unsigned long)crc);
        if (i < 3) {
            if (crc == checks[i].crc) continue;
            snprintf(message, sizeof message, "Sunny layout unconfirmed\n%s differs\nNo NAND writes.", label[i]);
            goto result;
        }
        for (unsigned j=0; j<sizeof versions / sizeof *versions; ++j)
            if (crc != versions[j].chunks[i-3]) candidates &= ~(1u<<j);
        if (crc == stock[i - 3]) ++matched;
        else if (!first) first = address;
    }
    if (candidates)
        snprintf(message, sizeof message, "%s detected.\nBoot area not verified.\nRun Check Cart. No writes.",
                 versions[__builtin_ctz(candidates)].label);
    else if (matched == 6)
        snprintf(message, sizeof message, "Sunny Flash maps match\nStock uDisk 1.45  6/6\nFull ARM7. Review only.\nNo NAND writes.");
    else
        snprintf(message, sizeof message, "Sunny Flash maps match\nStock uDisk 1.45  %u/6\nFirst difference %08X\nKeep backups. No NAND writes.", matched, first);
result:
    region_report("%s\n", message);
    nrio_disk_panel("Boot route review", message, true);
    return true;
}

#define SUNNY_MIXED_CRC UINT32_C(0x4a9ec16c)

// DS-Linker 1.23O has a zero-length wrapper and a revision-3 table.
// Fingerprint the complete table and every byte of the three blocks
// being replaced. The remaining 24 mapped chunks stay untouched.
#define LINKER_MAP UINT32_C(0x270672b9)
#define LINKER_PREFIX UINT32_C(0xf4d0da2a)
// Captured firmware occupies 256 KiB erase blocks. Check the actual geometry,
// then require the route-specific map, boot and payload checks below.
static bool legacy_geometry(const struct nrio_raw_info *info)
{
    return info->sectors && info->sectors == nrio_nand_sectors(info->nand_id) &&
           info->workspace_bytes == NRIO_RAW_WORKSPACE_BYTES && nrio_nand_pages(info->nand_id) == 128 &&
           nrio_recovery_pages_per_block() == 128;
}

#define STANDARD_DISK_MAP UINT32_C(0xd9d5e30a)
#define EXTENDED_DISK_MAP UINT32_C(0xaf0a3fdb)

// The active table, not the brand, establishes which sectors belong to
// uDisk. Check each sector twice, and pin even unused bytes for rechecks.
static bool inspect_disk_map(const struct nrio_raw_info *info, uint32_t *result,
                             uint32_t *extent, bool manual)
{
    if (extent) *extent = 0;
    uint32_t crc = UINT32_MAX;
    static uint8_t sector[SECTOR], again[SECTOR];
    bool terminated = false;
    unsigned entries = 0;
    if (info->sectors < 0x140000 / SECTOR) return false;
    for (unsigned off = 0; off < UDISK_ALLOCATION_BYTES; off += SECTOR) {
        uint32_t lba = (NRIO_RAW_SECONDARY_TABLE + off) / SECTOR;
        if (!nrio_recovery_read(lba, 1, sector) || !nrio_recovery_read(lba, 1, again) ||
            memcmp(sector, again, SECTOR)) return false;
        if (off < NRIO_RAW_TABLE_BYTES && !terminated) {
            for (unsigned j = 0; j < SECTOR; j += 4) {
                uint32_t address = word(sector + j);
                if (address == UINT32_MAX) { terminated = true; break; }
                if (address != UDISK_PAYLOAD_NAND_OFFSET + entries * MAP_BYTES ||
                    !full_map_entry(address, info->sectors)) return false;
                ++entries;
            }
        }
        crc = nrio_update_crc32(crc, sector, SECTOR);
    }
    *result = crc ^ UINT32_MAX;
    if (!terminated || !entries || memcmp(sector + SECTOR - 4, "gao", 4)) return false;
    const uint32_t revision = word(sector + SECTOR - 8);
    if (extent) *extent = entries * MAP_BYTES;
    // Only the managed installer can expand a whole-allocation legacy map.
    // The source ROM, unused tail and primary route are checked separately.
    if (entries < UDISK_BYTES / MAP_BYTES) {
        if (!extent || entries % (UDISK_ALLOCATION_BYTES / MAP_BYTES) ||
            (revision != 2 && revision != 3)) return false;
        return true;
    }
    // Manual replacement never expands or rewrites the map. An unfamiliar
    // footer revision is fine if the terminated contiguous extent fits
    // entirely below the 2 MiB boundary of the firmware area.
    if (manual) return entries <= (0x200000u - UDISK_PAYLOAD_NAND_OFFSET) / MAP_BYTES;
    if (entries == 72 && revision == 3 && *result == LINKER_MAP)
        return legacy_geometry(info);
    // Legacy hidden menus also use seven or eight whole allocations.
    // The managed write stays within the first six and keeps the map intact.
    if (entries >= UDISK_BYTES / MAP_BYTES && entries <= MAX_CUSTOM_BYTES / MAP_BYTES &&
        !(entries % (UDISK_ALLOCATION_BYTES / MAP_BYTES)) &&
        (revision == 2 || revision == 3)) return true;
    return entries > UDISK_BYTES / MAP_BYTES && revision == 1;
}

static bool disk_map(const struct nrio_raw_info *info, uint32_t *result)
{
    return inspect_disk_map(info, result, NULL, false);
}

// Marker v1 covers the compact image and erased padding, excluding the CRC itself.
// It identifies a build and detects damage. It does not authenticate its author.
static bool disk_marker(const uint8_t *header)
{
    uint32_t size = word(header + 0x80);
    return !memcmp(header + 0x170, "XULUDISK", 8) && word(header + 0x178) == 1 &&
           size >= SECTOR && size <= UDISK_BYTES && compact(header);
}

static uint32_t marker_crc_start(const uint8_t *header, unsigned bytes)
{
    uint32_t crc = nrio_update_crc32(UINT32_MAX, header, 0x17c);
    return nrio_update_crc32(crc, header + 0x180, bytes - 0x180);
}

static bool inspect_disk_source(const struct nrio_raw_info *info, bool sunny, uint32_t *result,
                                bool *marked)
{
    uint32_t expected = 0, check = 0;
    if (marked) *marked = false;
    static uint8_t sector[SECTOR], again[SECTOR];
    if (info->sectors < (UDISK_PAYLOAD_NAND_OFFSET + UDISK_BYTES) / SECTOR) return false;
    static const uint32_t interrupted[] = {
        0x2a344f16, 0x9bdab8b2, 0xd641bc7e, 0xda57ef03, 0xc3f8daab, 0x154803cc
    };
    uint32_t crc = UINT32_MAX, chunk = UINT32_MAX;
    bool exact = true;
    for (unsigned off = 0; off < UDISK_BYTES; off += SECTOR) {
        uint32_t lba = (UDISK_PAYLOAD_NAND_OFFSET + off) / SECTOR;
        if (!nrio_recovery_read(lba, 1, sector) || !nrio_recovery_read(lba, 1, again) ||
            memcmp(sector, again, SECTOR)) return false;
        if (marked && !off && disk_marker(sector)) {
            *marked = true;
            expected = word(sector + 0x17c);
            check = marker_crc_start(sector, SECTOR);
        } else if (marked && *marked) {
            check = nrio_update_crc32(check, sector, SECTOR);
        }
        crc = nrio_update_crc32(crc, sector, SECTOR);
        if (sunny) {
            chunk = nrio_update_crc32(chunk, sector, SECTOR);
            if ((off + SECTOR) % UDISK_ALLOCATION_BYTES == 0) {
                if ((chunk ^ UINT32_MAX) != interrupted[off / UDISK_ALLOCATION_BYTES]) exact = false;
                chunk = UINT32_MAX;
            }
        }
    }
    *result = crc ^ UINT32_MAX;
    if (marked && *marked) *marked = (check ^ UINT32_MAX) == expected;
    if (sunny && *result == SUNNY_MIXED_CRC && !exact) return false;
    return true;
}

static bool disk_source(const struct nrio_raw_info *info, bool sunny, uint32_t *result)
{
    return inspect_disk_source(info, sunny, result, NULL);
}

// The address can be populated even if a later header or ARM7 read failed.
static bool disk_route_matches(const struct nrio_raw_info *info, uint32_t expected_crc, uint32_t map_crc)
{
    struct nrio_boot_rom rom = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info->sectors);
    uint32_t current;
    if (!disk_map(info, &current) || current != map_crc) return false;
    enum nrio_boot_kind expected = (expected_crc == stock_payload.image_crc ||
                                   expected_crc == fire16_payload.image_crc) ?
                                   NRIO_BOOT_UDISK : NRIO_BOOT_COMPACT;
    return rom.address == UDISK_PAYLOAD_NAND_OFFSET && rom.kind == expected;
}

static bool legacy_file_menu(struct nrio_boot_rom rom, uint32_t mapped);

static bool original_disk_matches(const struct nrio_raw_info *info,
                                  const struct verified_source *route, uint32_t crc)
{
    if (route->manual) {
        uint32_t map;
        return inspect_disk_map(info,&map,NULL,true) && map==route->map_crc;
    }
    if (route->linker) {
        uint32_t map;
        return crc == LINKER_PREFIX && disk_map(info, &map) && map == LINKER_MAP;
    }
    if (route->legacy_extent) {
        uint32_t map, extent;
        return inspect_disk_map(info,&map,&extent,false) && map==route->map_crc &&
               extent==route->legacy_extent &&
               legacy_file_menu(nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE,info->sectors),extent);
    }
    if (!route->short_bytes) return disk_route_matches(info, crc, route->map_crc);
    uint32_t current, bytes;
    return inspect_disk_map(info, &current, &bytes, false) && bytes == route->short_bytes &&
           current == route->map_crc;
}

#define DISK_EMBEDDED "nitro:/XuluDisk-063.nds"
struct hidden_payload {
    bool embedded;
    const struct verified_source *disk_route;
    uint32_t disk_crc, target_crc;
    FILE *file;
    uint32_t chunks[MAX_CUSTOM_CHUNKS];
    uint32_t raw_bytes;
    // Only set by the custom installer, which queues table patches last.
    uint32_t payload_sectors;
    const char *table_label;
    uint32_t mapped_bytes;
    bool match_old_tail;
    const struct hidden_payload *previous;
};

static const char *region_block_label(const struct hidden_payload *source, uint32_t patch)
{
    if (!source || !source->table_label) return "Block";
    return patch < source->payload_sectors ? "uDisk payload" : source->table_label;
}

static bool read_custom_chunk(const struct hidden_payload *source, uint32_t i, uint8_t *buffer)
{
    if (!source->raw_bytes || i >= MAX_CUSTOM_CHUNKS) return false;
    uint32_t offset = i * UDISK_ALLOCATION_BYTES;
    memset(buffer, 0xff, UDISK_ALLOCATION_BYTES);
    if (offset >= source->raw_bytes) return true;
    if (fseek(source->file, offset, SEEK_SET)) return false;
    uint32_t bytes = source->raw_bytes - offset;
    if (bytes > UDISK_ALLOCATION_BYTES) bytes = UDISK_ALLOCATION_BYTES;
    return fread(buffer, 1, bytes, source->file) == bytes;
}

static bool load_bios_block(uint32_t lba, uint32_t sectors, uint8_t *buffer,
                            const struct hidden_payload *xulu)
{
    const uint32_t address = lba * SECTOR;
    if (address < UDISK_PAYLOAD_NAND_OFFSET) return true;
    if (address < UDISK_PAYLOAD_NAND_OFFSET || !buffer ||
        sectors * SECTOR % UDISK_ALLOCATION_BYTES) return false;
    uint32_t chunk = (address - UDISK_PAYLOAD_NAND_OFFSET) / UDISK_ALLOCATION_BYTES;
    for (uint32_t offset = 0; offset < sectors * SECTOR; offset += UDISK_ALLOCATION_BYTES, ++chunk) {
        if (xulu) {
            if (!read_custom_chunk(xulu, chunk, buffer + offset) ||
                (nrio_update_crc32(UINT32_MAX, buffer + offset, UDISK_ALLOCATION_BYTES) ^ UINT32_MAX)
                    != xulu->chunks[chunk]) return false;
        } else if (chunk >= NRIO_ASSET_UDISK_CHUNKS ||
                   !nrio_asset_expand(NRIO_ASSET_UDISK_0 + chunk, buffer + offset,
                                      UDISK_ALLOCATION_BYTES)) return false;
    }
    return true;
}

// Reopen the exact path after the user prompt. An old file handle can
// still read the original bytes after replacement. Reuse the block buffer
// to check all six allocations before any erase, then check each again
// during programming.
static bool recheck_disk_file(const char *root, struct hidden_payload *input, uint8_t *buffer)
{
    char path[64];
    if (!root || !input->file || !buffer) return false;
    int length = snprintf(path, sizeof path, "%s/XuluDisk.nds", root);
    if (length < 0 || (size_t)length >= sizeof path) return false;
    int closed = fclose(input->file);
    input->file = NULL;
    if (closed) return false;
    input->file = fopen(input->embedded ? DISK_EMBEDDED : path, "rb");
    if (!input->file || fseek(input->file, 0, SEEK_END) ||
        ftell(input->file) != (long)input->raw_bytes) return false;
    for (unsigned off = 0; off < UDISK_BYTES; off += UDISK_ALLOCATION_BYTES) {
        if (!load_bios_block((UDISK_PAYLOAD_NAND_OFFSET + off) / SECTOR,
                             UDISK_ALLOCATION_BYTES / SECTOR, buffer, input)) return false;
    }
    return true;
}

static bool same_udisk_main(const uint8_t *records, const uint8_t *image,
                            uint32_t first, uint32_t last)
{
    for (uint32_t page = first; page < last; ++page)
        if (memcmp(records + page * (PAGE + SPARE), image + page * PAGE, PAGE))
            return false;
    return true;
}

enum tail_reservation { TAIL_UNCHECKED, TAIL_UNVERIFIED, TAIL_VERIFIED };

// Check the exact snapshot that is backed up and used to authorize the
// write. Match whole unmapped portions, not just a few magic bytes.
static bool check_custom_tail(const struct hidden_payload *source, uint32_t block,
                              uint32_t extent, const uint8_t *records,
                              const uint8_t *incoming, FILE *log,
                              enum tail_reservation *reservation, bool *reclaim)
{
    for (uint32_t offset = 0; offset < extent; offset += UDISK_ALLOCATION_BYTES) {
        const uint32_t rom_offset = block + offset - UDISK_PAYLOAD_NAND_OFFSET;
        if (rom_offset + UDISK_ALLOCATION_BYTES <= source->mapped_bytes) continue;
        const uint32_t chunk = rom_offset / UDISK_ALLOCATION_BYTES;
        const uint32_t first = source->mapped_bytes > rom_offset
            ? (source->mapped_bytes - rom_offset) / PAGE : 0;
        const uint32_t last = UDISK_ALLOCATION_BYTES / PAGE;
        const uint8_t *old = records + (offset / PAGE) * (PAGE + SPARE);
        bool has_main = false;
        uint32_t dirty = last;
        for (uint32_t page = first; page < last; ++page) {
            const uint8_t *record = old + page * (PAGE + SPARE);
            if (dirty == last && !blank(record, PAGE + SPARE)) dirty = page;
            if (!blank(record, PAGE)) has_main = true;
        }
        if (dirty == last) continue;
        const char *match = NULL;
        // Only relax the check inside the stock six allocations, on a
        // verified safe-mode + contiguous secondary runtime layout.
        if (source->match_old_tail && chunk < NRIO_ASSET_UDISK_CHUNKS && has_main) {
            if (same_udisk_main(old, incoming + offset, first, last)) {
                match = "replacement";
            } else {
                uint8_t *reference = malloc(UDISK_ALLOCATION_BYTES);
                if (reference) {
                    if (nrio_asset_expand(NRIO_ASSET_UDISK_0 + chunk, reference,
                                          UDISK_ALLOCATION_BYTES) &&
                        same_udisk_main(old, reference, first, last))
                        match = "stock uDisk";
                    else if (source->previous && rom_offset < source->previous->raw_bytes &&
                             read_custom_chunk(source->previous, chunk, reference) &&
                             same_udisk_main(old, reference, first, last))
                        match = "previous uDisk";
                    free(reference);
                }
            }
        }
        // If the exact old image isn't available, prove the FTL starts
        // after the stock firmware window. The normal plan still verifies
        // spare records and backs up every block before asking to write.
        if (!match && source->match_old_tail && chunk < NRIO_ASSET_UDISK_CHUNKS) {
            if (*reservation == TAIL_UNCHECKED)
                *reservation = nrio_recovery_verify_udisk_reservation(
                    UDISK_PAYLOAD_NAND_OFFSET + UDISK_BYTES) ? TAIL_VERIFIED : TAIL_UNVERIFIED;
            if (*reservation == TAIL_VERIFIED) {
                *reclaim = true;
                if (log) fprintf(log, "Reserve uDisk expansion at 0x%08lX (outside FTL).\n",
                                 (unsigned long)(block + offset));
                continue;
            }
        }
        if (!match) {
            region_report("Unmapped uDisk data at %08lX.\n",
                          (unsigned long)(block + offset + dirty * PAGE));
            const char *reason = source->match_old_tail && chunk < NRIO_ASSET_UDISK_CHUNKS
                ? "NRIO physical map unverified.\n" : "Boot layout does not prove this range.\n";
            region_report("%s", reason);
            if (log) fputs(reason, log);
            if (source->match_old_tail && chunk < NRIO_ASSET_UDISK_CHUNKS) {
                region_report("Have the previous larger ROM?\n");
                region_report("Save as udisk-previous.nds\nin nrioFiles and retry.\n");
            }
            if (log) fprintf(log, "Unmapped uDisk data at %08lX.\n",
                             (unsigned long)(block + offset + dirty * PAGE));
            return false;
        }
        if (log) fprintf(log, "Recognized %s tail at 0x%08lX.\n", match,
                         (unsigned long)(block + offset));
    }
    return true;
}

static bool read_saved_block(FILE *backup, const struct nrio_raw_info *info,
                             uint32_t lba, uint8_t *snapshot)
{
    uint32_t header[4];
    return fread(header, sizeof(header), 1, backup) == 1 &&
           header[0] == lba && header[1] == info->nand_id && header[2] == info->workspace_bytes &&
           fread(snapshot, info->workspace_bytes, 1, backup) == 1 &&
           header[3] == nrio_update_crc32(UINT32_MAX, snapshot, info->workspace_bytes);
}

// Only the captured interrupted layout qualifies. The live boot blocks,
// map and six payload chunks identify it independently of old SD files.
static bool sunny_boot(const struct nrio_raw_info *info, uint8_t *snapshot)
{
    if (!snapshot || info->sectors != 0x200000 || !legacy_geometry(info))
        return false;
    // Pin all main and spare bytes including the banner, boot handoffs,
    // safe mode, extended map and unused second half of the map block.
    for (unsigned i = 0; i < 2; ++i) {
        if (!nrio_recovery_read_snapshot(i * 0x40000 / SECTOR, snapshot, info->workspace_bytes))
            return false;
        uint32_t crc = nrio_update_crc32(UINT32_MAX, snapshot, info->workspace_bytes);
        if (crc != (i ? 0x00b8f030u : 0xf2aa7918u)) return false;
    }
    return true;
}

// Firmware updates on unfamiliar compact primaries must leave the entire
// boot area intact. Capture its main and spare bytes independently of ID.
static bool boot_snapshot(const struct nrio_raw_info *info, uint8_t *snapshot, uint32_t *crc)
{
    unsigned pages = nrio_recovery_pages_per_block();
    if (!snapshot || (pages != 64 && pages != 128) ||
        info->workspace_bytes != pages * (PAGE + SPARE)) return false;
    *crc = UINT32_MAX;
    for (unsigned off = 0; off < SAFE_LIMIT; off += pages * PAGE) {
        if (!nrio_recovery_read_snapshot(off / SECTOR, snapshot, info->workspace_bytes)) return false;
        *crc = nrio_update_crc32(*crc, snapshot, info->workspace_bytes);
    }
    return true;
}

static bool unchanged_boot(const struct verified_source *route, const struct nrio_raw_info *info,
                           uint8_t *snapshot)
{
    uint32_t crc;
    if (route->sunny) return sunny_boot(info, snapshot);
    return (!route->compact_primary && !route->short_bytes && !route->linker && !route->manual && !route->legacy_fat) ||
           (boot_snapshot(info, snapshot, &crc) && crc == route->boot_crc);
}

/* Validate the whole backup before any erase. Checking only as each block
   is rewritten could stop halfway through if a later backup is corrupt. */
static bool validate_saved_region(FILE *backup, const struct nrio_raw_info *info,
                                  const struct nrio_sector_patch *patches, uint32_t count,
                                  uint32_t block_sectors, uint8_t *snapshot)
{
    long start = ftell(backup);
    if (start < 0) return false;
    for (uint32_t i = 0; i < count;) {
        uint32_t lba = patches[i].lba / block_sectors * block_sectors;
        if (!read_saved_block(backup, info, lba, snapshot)) return false;
        i = batch_limit(patches, count, i, lba, block_sectors);
    }
    return fgetc(backup) == EOF && !ferror(backup) && fseek(backup, start, SEEK_SET) == 0;
}

enum region_plan_mode { PLAN_WRITE, PLAN_CONVERSION, PLAN_PREVIEW };

static bool save_undo_manifest(const char *directory, struct nrio_undo_manifest *undo)
{
    char path[72], part[72];
    snprintf(path, sizeof(path), "%s/undo.bin", directory);
    snprintf(part, sizeof(part), "%s/undo.part", directory);
    FILE *file = fopen(part, "wb");
    if (!file) return false;
    bool ok = fwrite(undo, sizeof(*undo), 1, file) == 1;
    if (fclose(file)) ok = false;
    if (ok && rename(part, path) == 0) return true;
    remove(part);
    return false;
}

// A compact primary with a full ARM7 is not identified by the stock
// handoff signature. Limit edits to the dedicated 128 KiB safe-mode area.
// The secondary table may continue beyond the runtime's declared length.
struct safe_layout {
    struct verified_source route;
    uint32_t secondary_crc;
    unsigned mapped_count;
};

static bool compact_layout(const struct safe_layout *layout, uint32_t sectors, uint32_t *result)
{
    if (!same_primary_route(&layout->route, sectors)) return false;
    // The previous header may describe fewer chunks than this installation.
    for (unsigned i=0;i<layout->mapped_count;i++) {
        uint32_t address;
        if (!read_mapping(NRIO_RAW_PRIMARY_TABLE,i*MAP_BYTES,&address) ||
            address!=layout->route.primary_map[i]) return false;
    }
    struct nrio_boot_rom secondary = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, sectors);
    if ((secondary.kind != NRIO_BOOT_UDISK && secondary.kind != NRIO_BOOT_XULU &&
         secondary.kind != NRIO_BOOT_COMPACT) || !secondary.size ||
        secondary.size > NRIO_RAW_TABLE_BYTES / 4 * MAP_BYTES) return false;
    static uint8_t data[SECTOR], again[SECTOR];
    uint32_t crc = UINT32_MAX;
    for (uint32_t pos = 0; pos < NRIO_RAW_TABLE_BYTES; pos += SECTOR) {
        uint32_t lba = (NRIO_RAW_SECONDARY_TABLE + pos) / SECTOR;
        if (!nrio_recovery_read(lba, 1, data) || !nrio_recovery_read(lba, 1, again) ||
            memcmp(data, again, SECTOR)) return false;
        crc = nrio_update_crc32(crc, data, SECTOR);
        for (uint32_t j = 0; j < SECTOR; j += 4) {
            uint32_t addr = word(data + j);
            if ((pos+j)/4 * MAP_BYTES < secondary.size &&
                (!full_map_entry(addr, sectors) || addr < NRIO_RAW_SECONDARY_TABLE + NRIO_RAW_TABLE_BYTES))
                return false;
            if (addr >= 0x20000 && addr < SAFE_LIMIT) return false;
        }
    }
    if (!nrio_recovery_read(secondary.address / SECTOR, 1, data) ||
        !nrio_recovery_read(secondary.address / SECTOR, 1, again) ||
        memcmp(data, again, SECTOR) || !compact(data) || word(data + 0x80) != secondary.size)
        return false;
    *result = nrio_update_crc32(crc, data, SECTOR);
    return true;
}

/* Spool the complete physical block snapshots before authorizing any erase. */
static bool run_plan(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot,
                     const struct nrio_sector_patch *patches, uint32_t count,
                     const char *title, bool allow_padding, uint8_t *bios_data,
                     const struct verified_source *source, struct hidden_payload *xulu,
                     const char *warning, enum region_plan_mode mode, const struct safe_layout *layout)
{
    if (!count) {
        if (layout) nrio_disk_panel("Safe mode unchanged", "This ROM already matches.\nNo changes needed.", true);
        region_report("%s\n", "The mapped bytes already match.");
        return false;
    }
    uint32_t block_sectors = nrio_recovery_pages_per_block() * PAGE / SECTOR;
    const bool bios = bios_data != NULL;
    const bool preview = mode == PLAN_PREVIEW;
    struct nrio_undo_manifest undo = {
        .nand_id = info->nand_id, .sectors = info->sectors,
        .pages = nrio_recovery_pages_per_block(),
    };
    uint32_t ram_crc[7];
    char directory[48] = {0}, path[72] = {0}, temporary[72] = {0};
    FILE *backup = NULL, *log = NULL;
    bool success = false, write_attempted = false, backup_verified = false, cancelled = false;
    uint32_t verified_blocks = 0, active_lba = 0;
    if (root && !preview) {
        if (!make_backup_dir(root, directory)) {
            if (xulu && xulu->disk_route)
                nrio_disk_panel("Backup unavailable", "Cannot save the cart backup.\nCheck free space and write\naccess in nrioFiles.\nNo firmware changes.", true);
            region_report("%s\n", "Could not create backup folder.");
            return false;
        }
        snprintf(path, sizeof(path), "%s/blocks.bin", directory);
        snprintf(temporary, sizeof(temporary), "%s/blocks.part", directory);
        backup = fopen(temporary, "wb");
        if (!backup) {
            if (xulu && xulu->disk_route)
                nrio_disk_panel("Backup unavailable", "Cannot save the cart backup.\nCheck free space and write\naccess in nrioFiles.\nNo firmware changes.", true);
            region_report("%s\n", "Could not open backup file.");
            return false;
        }

        char log_path[72];
        snprintf(log_path, sizeof(log_path), "%s/SESSION.TXT", directory);
        log = fopen(log_path, "w");
        if (log) fprintf(log, "%s\nNAND ID %08lX\n", title, (unsigned long)info->nand_id);
    }
    const char signature[8] = "NRIOREG1";
    uint32_t expected_blocks = 0;
    for (uint32_t i = 0; i < count; ++expected_blocks) {
        uint32_t lba = patches[i].lba / block_sectors * block_sectors;
        i = batch_limit(patches, count, i, lba, block_sectors);
    }
    if (mode == PLAN_CONVERSION && (!backup || expected_blocks > NRIO_UNDO_MAX_BLOCKS))
        goto done;
    if (!root && !preview && (!bios || expected_blocks > sizeof(ram_crc) / sizeof(*ram_crc))) return false;
    if (backup && (fwrite(signature, sizeof(signature), 1, backup) != 1 ||
        fwrite(&expected_blocks, sizeof(expected_blocks), 1, backup) != 1)) {
        region_report("%s\n", "Could not write backup header.");
        goto done;
    }

    uint32_t block_count = 0;
    bool leave_padding_erased = false;
    bool reclaim_tail = false;
    enum tail_reservation reservation = TAIL_UNCHECKED;
    for (uint32_t i = 0; i < count;) {
        uint32_t lba = patches[i].lba / block_sectors * block_sectors;
        uint32_t end = batch_limit(patches, count, i, lba, block_sectors);
        if (bios && lba && !load_bios_block(lba, block_sectors, bios_data, xulu)) {
            region_report("%s\n", "Could not decode uDisk block.");
            goto done;
        }
        if (!nrio_recovery_read_snapshot(lba, snapshot, info->workspace_bytes)) {
            region_report("%s\n", "Stopped during read-only check.");
            report_region_write_error();
            goto done;
        }
        if (xulu && xulu->table_label && i < xulu->payload_sectors &&
            !check_custom_tail(xulu, lba * SECTOR, (end - i) * SECTOR,
                               snapshot, bios_data, log, &reservation, &reclaim_tail))
            goto done;
        const bool preflight = bios && lba >= UDISK_SECONDARY_MAP_NAND_OFFSET / SECTOR
            ? nrio_recovery_patch_udisk_snapshot(lba, snapshot, patches + i, end - i, false)
            : nrio_recovery_patch_snapshot(lba, snapshot, patches + i, end - i, false, false);
        if (!preflight) {
            if (!allow_padding || lba ||
                !nrio_recovery_patch_snapshot(lba, snapshot, patches + i, end - i, false, true)) {
                region_report("%s\n", "Stopped during read-only check.");
                report_region_write_error();
                report_boot_tail_hint();
                goto done;
            }
            if (!nrio_confirm_padding_erase()) {
                region_report("%s\n", "Padding exception declined.");
                if (log) fputs("Padding exception declined.\n", log);
                goto done;
            }
            leave_padding_erased = true;
            region_report("%s\n", "Page 0xE will be left erased.");
            if (log) fputs("Page 0xE will be left erased.\n", log);
        }

        uint32_t header[] = {lba, info->nand_id, info->workspace_bytes,
                             nrio_update_crc32(UINT32_MAX, snapshot, info->workspace_bytes)};
        if (mode == PLAN_CONVERSION) {
            undo.blocks[block_count] = (struct nrio_undo_block){lba, header[3],
                                                               nrio_recovery_planned_crc()};
            ++undo.count;
        }
        if (!backup && !preview) ram_crc[block_count] = header[3];
        if (backup && (fwrite(header, sizeof(header), 1, backup) != 1 ||
            fwrite(snapshot, info->workspace_bytes, 1, backup) != 1)) {
            region_report("%s\n", "Could not save block backup.");
            goto done;
        }
        const char *label = region_block_label(xulu, i);
        if (xulu && xulu->disk_route) {
            // Keep each row below 32 columns, including the secondary map.
            region_report("%lu/%lu %-8s %08lX OK\n", (unsigned long)block_count + 1,
                          (unsigned long)expected_blocks, i < xulu->payload_sectors ? "Firmware" : "Boot map",
                          (unsigned long)lba * SECTOR);
        } else if (block_count < 8) {
            region_report("%s 0x%08lX ready\n", label, (unsigned long)lba * SECTOR);
        }
        if (log) fprintf(log, "%s 0x%08lX backed up, CRC %08lX\n",
                         label, (unsigned long)lba * SECTOR, (unsigned long)header[3]);
        ++block_count;
        i = end;
    }
    if (backup) {
        int flush_result = fclose(backup);
        backup = NULL;
        if (flush_result || rename(temporary, path)) {
            region_report("%s\n", "Could not save block backup.");
            goto done;
        }
        temporary[0] = '\0';
    }
    if (preview && xulu && xulu->disk_route) {
        char review[224];
        const struct verified_source *route = xulu->disk_route;
        const unsigned long target = xulu->target_crc;
        snprintf(review, sizeof review,
                 NRIO_TARGET_ROW "%s\nSource\t%s\nBlocks checked\t%lu\n%s\n"
                 "#Next, return and select\nInstall / update XuluDisk",
                 target, target == NRIO_XULUDISK_CRC ? NRIO_XULUDISK_LABEL : "Local XuluDisk build",
                 xulu->embedded ? "Built in" : "SD / storage",
                 (unsigned long)block_count,
                 route->sunny ? "Interrupted uDisk found" :
                 route->short_bytes ? "Expand map. Safe mode kept." :
                 route->map_crc == STANDARD_DISK_MAP ? "Safe mode kept." : "Both boot maps kept.");
        if (route->linker)
            snprintf(review,sizeof review,NRIO_LEGACY_REVIEW,target,(unsigned long)block_count);
        if (route->manual)
            snprintf(review,sizeof review,NRIO_TARGET_ROW "Boot maps stay in place.\n"
                     "Blocks checked\t%lu\nMap CRC\t%08lX\nInstalled CRC\t%08lX\n"
                     "Compatibility unproven.\nNo writes made.",target,(unsigned long)block_count,
                     (unsigned long)route->map_crc,(unsigned long)xulu->disk_crc);
        nrio_disk_panel("Review passed", review, true);
        region_report("Review passed.\n%lu blocks reviewed.\nSafe mode kept. No writes.\n",
                      (unsigned long)block_count);
        success = true;
        goto done;
    }
    if (preview) {
        nrio_region_screen("Conversion preview");
        region_report("Current boot ROM at 0x040000.\n"
                      "Primary map: 008000-017FFF\n"
                      "Safe mode:   020000-03FFFF\n"
                      "Second map:  040000-05FFFF\n"
                      "Stock uDisk: 080000-13FFFF\n"
                      "%lu erase block(s).\n"
                      "All checks passed. No writes.\n", (unsigned long)block_count);
        if (warning) region_report("%s\n", warning);
        success = true;
        goto done;
    }
    if (mode == PLAN_CONVERSION) nrio_undo_seal(&undo);
    if (mode == PLAN_CONVERSION &&
        (!nrio_undo_valid(&undo, info->nand_id, info->sectors, undo.pages) ||
         !save_undo_manifest(directory, &undo))) {
        region_report("Could not save undo manifest.\n");
        goto done;
    }
    nrio_region_screen(title);
    if (root) region_report("Saved %lu block(s) to\n%s\n", (unsigned long)block_count, directory);
    else region_report("%s\n", "No separate backup storage.\nOnly in-memory checks.\nKeep power on during update.");
    if (leave_padding_erased) puts("Page 0xE will be left erased.");
    if (reclaim_tail) {
        const char *message = "Extra uDisk blocks backed up.\n"
                              "Verified outside FAT data.\n";
        region_report("%s", message);
        if (log) fputs(message, log);
    }
    if (warning) {
        region_report("%s\n", warning);
        if (log) fprintf(log, "%s\n", warning);
    }
    if (log) fflush(log);
    if (layout) {
        char body[224];
        snprintf(body, sizeof body, "!Replace safe mode?\nThe cart may fail to boot if\nthe ROM is incompatible.\n"
                 "Both boot maps stay in place.\n#Backup folder\n%s\nKeep power connected.", directory);
        if (layout->mapped_count*MAP_BYTES >= layout->route.primary.size+MAP_BYTES)
            snprintf(body,sizeof body,"!Use next mapped chunk?\nARM9 changes. Boot untested.\nKeep both boot maps.\n#Backup folder\n%s\nKeep power connected.",directory);
        nrio_disk_panel("Replace safe mode", body, false);
    }
    if (bios && mode == PLAN_WRITE) {
        char body[224];
        snprintf(body, sizeof body, "!Write hidden firmware?\nBlocks\t%lu\n#Backup location\n%s\n"
                 "Review the warning above.\nKeep power connected.\nHold L and R, then press A.",
                 (unsigned long)block_count, root ? directory : "No external backup");
        if (xulu && xulu->disk_route) {
            const struct verified_source *route = xulu->disk_route;
            const unsigned long target = xulu->target_crc;
            if (route->manual)
                snprintf(body,sizeof body,NRIO_TARGET_ROW "!Replace hidden firmware?\nBlocks\t%lu\n%s\n"
                         "Verify backups on PC first.\n#Firmware backup\n%s",
                         target,(unsigned long)block_count,route->legacy_fat ?
                         "Save status unknown." : "Compatibility unproven.",directory);
            else if (route->legacy_fat)
                snprintf(body,sizeof body,NRIO_LEGACY_CONFIRM,target,directory);
            else if (route->sunny)
                snprintf(body, sizeof body, NRIO_TARGET_ROW "!Repair interrupted uDisk?\n"
                         "XuluDisk / 3 blocks\nBackup of incomplete firmware\n%s\n"
                         "No stock restore from this copy.\nKeep power connected.",target,directory);
            else
                snprintf(body, sizeof body, NRIO_TARGET_ROW "!Write hidden firmware?\nBlocks\t%lu\n"
                         "#Backup location\n%s\nReview the warning above.\nKeep power connected.",
                         target,(unsigned long)block_count,directory);
        }
        nrio_disk_panel(title, body, false);
    }
    if (!nrio_confirm_write()) {
        cancelled = true;
        nrio_region_screen("Write cancelled");
        region_report("%s\n", "Cancelled before write.");
        if (log) fputs("Cancelled before write.\n", log);
        goto done;
    }

    if (xulu && xulu->disk_route) {
        uint32_t current;
        if ((reclaim_tail && !nrio_recovery_verify_udisk_reservation(UDISK_PAYLOAD_NAND_OFFSET + UDISK_BYTES)) ||
            !unchanged_boot(xulu->disk_route, info, snapshot) ||
            !same_primary_route(xulu->disk_route, info->sectors) ||
            !original_disk_matches(info, xulu->disk_route, xulu->disk_crc) ||
            !disk_source(info, xulu->disk_route->sunny, &current) || current != xulu->disk_crc) {
            region_report("Boot data changed. No writes.\n");
            goto done;
        }
    }
    if (source && source->preserve_map) {
        uint32_t live;
        if (!unchanged_boot(source, info, snapshot) ||
            !same_primary_route(source, info->sectors) ||
            !disk_route_matches(info, source->archive->image_crc[0], source->map_crc) ||
            !disk_source(info, false, &live) || live != source->archive->image_crc[0]) {
            region_report("Source firmware changed.\nNo NAND writes were made.\n");
            goto done;
        }
    } else if (source && (!same_primary_route(source, info->sectors) ||
                   (source->archive
                        ? !verify_archive_source(info, source->archive, source->local_disk, source->table, snapshot)
                        : bypass_source_payload(info, source->table, false) != source->payload))) {
        nrio_region_screen("Write stopped");
        region_report("%s\n", "Source firmware changed.\nNo NAND writes were made.");
        goto done;
    }
    nrio_region_screen("Writing NAND");
    if (root) {
        puts("Opening verified backup.\nDo not turn off the console.");
        backup = fopen(path, "rb");
        char tag[sizeof(signature)];
        uint32_t saved_blocks;
        if (!backup || fread(tag, sizeof(tag), 1, backup) != 1 || memcmp(tag, signature, sizeof(tag)) ||
            fread(&saved_blocks, sizeof(saved_blocks), 1, backup) != 1 || saved_blocks != block_count ||
            !validate_saved_region(backup, info, patches, count, block_sectors, snapshot)) {
            nrio_region_screen("Write stopped");
            region_report("%s\n", "Block backup did not verify.\nNo NAND writes were made.");
            goto done;
        }
        backup_verified = true;
    } else {
        puts("Rechecking NAND in memory.\nDo not turn off the console.");
    }

    if (xulu && xulu->disk_route) {
        region_report("Rechecking XuluDisk file...\n");
        if (!recheck_disk_file(root, xulu, bios_data)) {
            nrio_region_screen("Write stopped");
            region_report("XuluDisk file changed or\nread failed. No writes.\n");
            if (log) fputs("XuluDisk file recheck failed before erase.\n", log);
            goto done;
        }
    }

    if (layout) {
        uint32_t crc;
        if (!compact_layout(layout, info->sectors, &crc) || crc != layout->secondary_crc) {
            region_report("Boot maps changed. No writes.\n");
            goto done;
        }
    }
    uint32_t current_block = 1;
    for (uint32_t i = 0; i < count; ++current_block) {
        uint32_t lba = patches[i].lba / block_sectors * block_sectors;
        uint32_t end = batch_limit(patches, count, i, lba, block_sectors);
        active_lba = lba;
        bool matching;
        if (backup) {
            matching = read_saved_block(backup, info, lba, snapshot);
        } else {
            matching = nrio_recovery_read_snapshot(lba, snapshot, info->workspace_bytes) &&
                       ram_crc[current_block - 1] == nrio_update_crc32(UINT32_MAX, snapshot, info->workspace_bytes);
        }
        if (!matching || (bios && lba && !load_bios_block(lba, block_sectors, bios_data, xulu))) {
            nrio_region_screen("Write stopped");
            region_report("%s\n", "Saved data changed or read failed.");
            goto done;
        }
        nrio_region_screen("Writing NAND");
        if (bios && mode == PLAN_WRITE) {
            char body[144];
            snprintf(body, sizeof body, "Block\t%lu / %lu\nAddress\t0x%08lX\n"
                     "Writing and verifying...\n!Do not interrupt power.",
                     (unsigned long)current_block,(unsigned long)block_count,(unsigned long)lba * SECTOR);
            nrio_disk_panel("Writing firmware", body, false);
        }
        printf("Block %lu/%lu at 0x%08lX\n", (unsigned long)current_block,
               (unsigned long)block_count, (unsigned long)lba * SECTOR);
        const char *label = region_block_label(xulu, i);
        if (xulu && xulu->table_label) puts(label);
        puts("Checking, writing, verifying.\nDo not turn off the console.");
        if (log) {
            fprintf(log, "Checking and writing %s 0x%08lX.\n",
                    xulu && xulu->table_label ? label : "block", (unsigned long)lba * SECTOR);
            fflush(log);
        }
        const bool verified = bios && lba >= UDISK_SECONDARY_MAP_NAND_OFFSET / SECTOR
            ? nrio_recovery_patch_udisk_snapshot(lba, snapshot, patches + i, end - i, true)
            : nrio_recovery_patch_snapshot(lba, snapshot, patches + i, end - i, true,
                                           !lba && leave_padding_erased);
        if (!verified) {
            struct nrio_raw_write_error error;
            nrio_recovery_get_write_error(&error);
            write_attempted |= error.stage == NRIO_RAW_WRITE_ERASE ||
                               error.stage == NRIO_RAW_WRITE_PROGRAM ||
                               error.stage == NRIO_RAW_WRITE_VERIFY_READ ||
                               error.stage == NRIO_RAW_WRITE_VERIFY_DATA;
            nrio_region_screen("Write stopped");
            report_region_write_error();
            goto done;
        }
        // A verified block might already match. Once processing passed the
        // write call, don't claim that NAND is unchanged on a later failure.
        ++verified_blocks;
        write_attempted = true;
        if (log) {
            fprintf(log, "%s 0x%08lX verified.\n", label, (unsigned long)lba * SECTOR);
            fflush(log);
        }
        i = end;
    }
    // Keep the session open until the full image and both routes have
    // been checked. A successful page readback alone is insufficient.
    const struct verified_source *route = xulu ? xulu->disk_route : source;
    if (route) {
        uint32_t check;
        uint32_t expected = xulu ? xulu->target_crc : stock_payload.image_crc;
        nrio_region_screen("Final verification");
        nrio_disk_panel("Final verification", "Checking boot routes and data.\n!Do not interrupt power.", false);
        if (!unchanged_boot(route, info, snapshot) ||
            !same_primary_route(route, info->sectors) ||
            (route->manual ? (!original_disk_matches(info,route,expected) ||
                nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE,info->sectors).kind!=NRIO_BOOT_COMPACT) :
                !disk_route_matches(info, expected, route->short_bytes ? route->expanded_crc :
                                    (xulu || route->preserve_map) ? route->map_crc : STANDARD_DISK_MAP)) ||
            !disk_source(info, route->sunny, &check) || check != expected) {
            nrio_region_screen("Final check failed");
            const char *failure = "Final verification failed.\nKeep backup. Run Check Cart.";
            region_report("%s\n", failure);
            if (log) fprintf(log, "%s\n", failure);
            goto done;
        }
    }
    nrio_region_screen("Write complete");
    if (xulu && xulu->disk_route) {
        char body[224];
        snprintf(body, sizeof body, NRIO_XULUDISK_LABEL " verified.\nSafe mode kept.\n"
                 "#Keep your backup folder\n%s\nPower off. Hold L + R when\n"
                 "starting the N-Card to check\nrecovery.", directory);
        if (xulu->disk_route->manual)
            snprintf(body, sizeof body, NRIO_XULUDISK_LABEL " verified.\nBoth boot maps preserved.\n"
                     "Keep the SD backup.\nRun Check Cart again.\nOnly format known legacy\n"
                     "or empty filesystems.\n!Format erases files and saves.");
        nrio_disk_panel("Write complete", xulu->disk_route->legacy_fat && !xulu->disk_route->manual ?
                        NRIO_LEGACY_DONE : body, true);
    } else {
        nrio_disk_panel("Write complete", "All rewritten blocks verified.\nKeep your backup.", true);
    }
    const char *result = leave_padding_erased
        ? "Other pages verified exactly.\nPage 0xE left erased."
        : "All rewritten blocks verified.";
    region_report("%s\n", result);
    if (log) fprintf(log, "%s\n", result);
    success = true;
done:
    if (!success) {
        if (cancelled) {
            nrio_disk_panel("Cancelled", "Stopped before writing.\nNo NAND changes made.", true);
        } else if (write_attempted && backup_verified) {
            char body[224];
            snprintf(body, sizeof body, "!Update incomplete\nVerified blocks\t%lu / %lu\n"
                     "Do not retry or format.\n#Keep this backup folder\n%s\n"
                     "Keep any older backups too.", (unsigned long)verified_blocks,
                     (unsigned long)expected_blocks, directory);
            nrio_disk_panel("Write stopped", body, true);
        } else {
            nrio_disk_panel("Operation stopped", write_attempted ?
                            "!NAND may be partly updated.\nKeep the backup.\nSee the top screen for details." :
                            "No NAND changes made.\nSee the top screen for details.", true);
        }
        const char *state = write_attempted ? "NAND may be partly updated." : "No NAND changes made.";
        region_report("%s\n", state);
        if (write_attempted) region_report("Blocks verified: %lu/%lu\n",
                                           (unsigned long)verified_blocks, (unsigned long)expected_blocks);
        if (log) region_report("Report: %s/\nSESSION.TXT\n", directory);
        if (log) {
            fprintf(log, "%s\n", state);
            if (write_attempted)
                fprintf(log, "Blocks verified: %lu/%lu. Last attempted block: 0x%08lX.\n",
                        (unsigned long)verified_blocks, (unsigned long)expected_blocks,
                        (unsigned long)active_lba * SECTOR);
            if (backup_verified) fprintf(log, "Verified backup file: %s\n", path);
            else if (!*temporary) fprintf(log, "Backup not verified: %s\n", path);
        }
    }
    if (log) {
        struct nrio_raw_write_error error;
        nrio_recovery_get_write_error(&error);
        if (error.stage) {
            char message[128];
            nrio_format_write_error(message, sizeof(message), &error);
            fputs(message, log);
            if (error.stage == NRIO_RAW_WRITE_SNAPSHOT_READBACK)
                fprintf(log, "Physical NAND page starts at 0x%08lX.\n",
                        (unsigned long)error.page * PAGE);
        }
        fclose(log);
    }
    if (backup) fclose(backup);
    if (*temporary) remove(temporary);
    return success;
}

static bool check_undo_blocks(FILE *backup, const struct nrio_raw_info *info,
                              const struct nrio_undo_manifest *undo, uint8_t *original,
                              uint8_t *live, bool changed[NRIO_UNDO_MAX_BLOCKS])
{
    if (fseek(backup, 0, SEEK_SET)) return false;
    char tag[8];
    uint32_t count;
    if (fread(tag, sizeof(tag), 1, backup) != 1 || memcmp(tag, "NRIOREG1", sizeof(tag)) ||
        fread(&count, sizeof(count), 1, backup) != 1 || count != undo->count) return false;
    for (unsigned i = 0; i < count; ++i) {
        const struct nrio_undo_block block = undo->blocks[i];
        if (!read_saved_block(backup, info, block.lba, original) ||
            nrio_update_crc32(UINT32_MAX, original, info->workspace_bytes) != block.before) {
            region_report("Backup mismatch at 0x%06lX.\n", (unsigned long)block.lba * SECTOR);
            return false;
        }
        if (!nrio_recovery_read_snapshot(block.lba, live, info->workspace_bytes)) {
            report_region_write_error();
            return false;
        }
        const enum nrio_undo_match match = nrio_undo_match(
            nrio_update_crc32(UINT32_MAX, live, info->workspace_bytes), block);
        if (match == NRIO_UNDO_UNKNOWN) {
            region_report("Live block differs at 0x%06lX.\n", (unsigned long)block.lba * SECTOR);
            return false;
        }
        changed[i] = match == NRIO_UNDO_RESTORE;
    }
    return fgetc(backup) == EOF && !ferror(backup);
}

void nrio_restore_conversion(const char *root, unsigned index, const struct nrio_raw_info *info,
                             uint8_t *snapshot)
{
    nrio_region_screen("Restore saved conversion");
    if (!root || index > 999) return;
    char path[72];
    snprintf(path, sizeof(path), "%s/region-%03u/undo.bin", root, index);
    FILE *manifest = fopen(path, "rb");
    struct nrio_undo_manifest undo;
    bool valid = manifest && fread(&undo, sizeof(undo), 1, manifest) == 1 &&
                 fgetc(manifest) == EOF && !ferror(manifest);
    if (manifest) fclose(manifest);
    if (!valid || !nrio_undo_valid(&undo, info->nand_id, info->sectors, nrio_recovery_pages_per_block())) {
        puts("No valid matching undo manifest.\nNo NAND changes made.");
        return;
    }

    snprintf(path, sizeof(path), "%s/region-%03u/blocks.bin", root, index);
    FILE *backup = fopen(path, "rb");
    uint8_t *live = malloc(info->workspace_bytes);
    bool changed[NRIO_UNDO_MAX_BLOCKS];
    unsigned attempted = 0;
    if (!backup || !live || !check_undo_blocks(backup, info, &undo, snapshot, live, changed)) {
        puts("Could not verify this session.\nNo NAND changes made.");
        goto done;
    }
    printf("region-%03u  NAND %08lX\n", index, (unsigned long)info->nand_id);
    unsigned total = 0;
    for (unsigned i = 0; i < undo.count; ++i) {
        if (!changed[i]) continue;
        if (total < 5)
            printf("Restore block at 0x%06lX\n", (unsigned long)undo.blocks[i].lba * SECTOR);
        ++total;
    }
    if (!total) {
        puts("Session already matches backup.\nNo NAND changes made.");
        goto done;
    }
    if (total > 5) printf("Plus %u more block(s).\n", total - 5);
    puts("This restores the old boot route.\nKeep power on during the write.");
    if (!nrio_confirm_write()) goto done;

    // Recheck the complete session after confirmation as well. A partially
    // programmed block with unknown contents is never a match for undo.
    bool rechecked[NRIO_UNDO_MAX_BLOCKS];
    if (!check_undo_blocks(backup, info, &undo, snapshot, live, rechecked) ||
        memcmp(changed, rechecked, undo.count * sizeof(*changed)) ||
        fseek(backup, 12, SEEK_SET)) {
        puts("Session changed after preview.\nNo NAND changes made.");
        goto done;
    }
    for (unsigned i = 0; i < undo.count; ++i) {
        const struct nrio_undo_block block = undo.blocks[i];
        if (!read_saved_block(backup, info, block.lba, snapshot) ||
            nrio_update_crc32(UINT32_MAX, snapshot, info->workspace_bytes) != block.before)
            goto interrupted;
        if (!changed[i]) continue;
        nrio_region_screen("Restoring session");
        printf("Block at 0x%06lX\nChecking, writing, verifying.\n", (unsigned long)block.lba * SECTOR);
        if (!nrio_recovery_restore_session_block(block.lba, snapshot, block.after)) {
            struct nrio_raw_write_error error;
            nrio_recovery_get_write_error(&error);
            if (error.stage == NRIO_RAW_WRITE_ERASE || error.stage == NRIO_RAW_WRITE_PROGRAM ||
                error.stage == NRIO_RAW_WRITE_VERIFY_READ || error.stage == NRIO_RAW_WRITE_VERIFY_DATA)
                ++attempted;
            report_region_write_error();
            goto interrupted;
        }
        ++attempted;
    }
    puts("Original boot region verified.\nRestart to test the cart.");
    goto done;
interrupted:
    puts(attempted ? "Restore stopped. NAND may\nbe partly updated." :
                     "Restore stopped. No changes made.");
done:
    free(live);
    if (backup) fclose(backup);
}

static bool load_range(const uint8_t *header, unsigned field, uint32_t lo, uint32_t hi)
{
    uint32_t entry = word(header + field + 4) & ~1u;
    uint32_t load = word(header + field + 8), bytes = word(header + field + 12);
    return !(load % 4) && load >= lo && load < hi && bytes <= hi - load &&
           entry >= load && entry - load < bytes;
}

static bool replacement_header(const uint8_t *rom, size_t length)
{
    if (length < SECTOR || !compact(rom)) return false;
    uint32_t size = word(rom + 0x80);
    if (size > length || !section_valid(rom, size, 0x20) || !section_valid(rom, size, 0x30))
        return false;
    bool arm7_main = load_range(rom, 0x30, 0x02000000, 0x023bfe00);
    if (!load_range(rom, 0x20, 0x02000000, 0x023bfe00) ||
        (!arm7_main && !load_range(rom, 0x30, 0x037f8000, 0x03810000)))
        return false;
    uint32_t arm9 = word(rom + 0x28), arm7 = word(rom + 0x38);
    if (arm7_main && arm9 < arm7 + word(rom + 0x3c) && arm7 < arm9 + word(rom + 0x2c))
        return false;
    return size == length || blank(rom + size, length - size);
}

static uint8_t *read_original_rom(const uint32_t *mapped, uint32_t size)
{
    uint32_t sectors = (size + SECTOR - 1) / SECTOR;
    uint8_t *rom = malloc(sectors * SECTOR);
    if (!rom) {
        region_report("%s\n", "Could not allocate original ROM.");
        return NULL;
    }
    const uint32_t chunk = MAP_BYTES / SECTOR;
    for (uint32_t i = 0; i < sectors; i += chunk) {
        uint32_t count = sectors - i < chunk ? sectors - i : chunk;
        if (!nrio_recovery_read(mapped[i / chunk] / SECTOR, count, rom + i * SECTOR)) {
            region_report("Could not read original ROM\nat offset 0x%lX.\n", (unsigned long)i * SECTOR);
            free(rom);
            return NULL;
        }
    }
    return rom;
}

static bool recognized_map(struct nrio_boot_rom rom)
{
    return rom.kind == NRIO_BOOT_STOCK || rom.kind == NRIO_BOOT_PATCHED ||
           rom.kind == NRIO_BOOT_UDISK || rom.kind == NRIO_BOOT_XULU ||
           rom.kind == NRIO_BOOT_COMPACT || rom.kind == NRIO_BOOT_DIRECT_DS;
}

/* Some single-game carts route straight to an ordinary DS ROM. A valid
   header bounds the live map so new safe-mode data cannot overlap it. */
struct nrio_boot_rom nrio_inspect_primary_route(uint32_t sectors)
{
    struct nrio_boot_rom rom = nrio_inspect_boot(NRIO_RAW_PRIMARY_TABLE, sectors);
    uint8_t header[SECTOR];
    if (rom.kind != NRIO_BOOT_UNKNOWN || rom.address != NRIO_RAW_SECONDARY_TABLE)
        return rom;
    if (!nrio_recovery_read(rom.address / SECTOR, 1, header)) {
        rom.kind = NRIO_BOOT_READ_ERROR;
        return rom;
    }
    uint32_t size = word(header + 0x80);
    if (compact(header) || size < SECTOR ||
        nrio_safe_mode_crc16(header, 0x15e) != (header[0x15e] | header[0x15f] << 8) ||
        !section_valid(header, size, 0x20) || !section_valid(header, size, 0x30))
        return rom;
    rom.size = size;
    rom.kind = NRIO_BOOT_DIRECT_DS;
    return rom;
}

bool nrio_boot_tail_layout(const uint8_t *header, struct nrio_boot_rom boot)
{
    if (memcmp(header, "DSGBA PA", 8) || memcmp(header + 0xc, "DSGB", 4) ||
        word(header + 0x20) != 0x4000 || word(header + 0x2c) != 0x4000 ||
        word(header + 0x30) != 0x8800 || word(header + 0x3c) != 0x40 ||
        word(header + 0x68) != 0x8038)
        return false;
    const bool safe = boot.kind == NRIO_BOOT_STOCK || boot.kind == NRIO_BOOT_PATCHED;
    return safe ? boot.address == 0x20000 :
                  boot.address == NRIO_RAW_SECONDARY_TABLE && recognized_map(boot);
}

static bool map_disjoint(uint32_t table, struct nrio_boot_rom rom, uint32_t sectors,
                         uint32_t lo, uint32_t hi)
{
    if (!recognized_map(rom)) return false;
    if (!rom.size || rom.size > NRIO_RAW_TABLE_BYTES / 4 * MAP_BYTES) return false;
    for (uint32_t offset = 0; offset < rom.size; offset += MAP_BYTES) {
        uint32_t address;
        if (!read_mapping(table, offset, &address) || !full_map_entry(address, sectors) ||
            (address >= lo && address < hi)) return false;
    }
    return true;
}

static void put_word(uint8_t *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) out[i] = (uint8_t)(value >> (8 * i));
}

// A stock ARM7 relocation sometimes leaves the old header CRC in place.
// Reconstruct only the three fields the patch changes. A damaged header
// must not become valid just because we can compute a new checksum.
static bool prepare_safe_image(uint8_t *image, size_t length)
{
    if (replacement_header(image, length)) return true;
    if (length < SECTOR) return false;
    const uint16_t stored = image[0x15e] | (image[0x15f] << 8);
    const uint16_t computed = nrio_safe_mode_crc16(image, 0x15e);
    const uint32_t size = word(image + 0x80), src = word(image + 0x30);
    if (stored != computed && size <= length && section_valid(image, size, 0x30) &&
        src % SECTOR == 0 && word(image + 0x34) == 0x02380000 &&
        word(image + 0x38) == 0x02380000 && word(image + 0x3c) == SECTOR &&
        safe_mode_payload_word(image + src, 0x02380000, SECTOR)) {
        uint8_t original[0x15e];
        memcpy(original, image, sizeof original);
        put_word(original + 0x34, 0x03800000);
        put_word(original + 0x38, 0x03800000);
        put_word(original + 0x3c, 0x38);
        if (nrio_safe_mode_crc16(original, sizeof original) == stored) {
            image[0x15e] = computed;
            image[0x15f] = computed >> 8;
            if (replacement_header(image, length)) {
                region_report("ARM7 relocation recognized.\nHeader CRC %04X -> %04X in RAM.\nSD file unchanged.\n",
                              (unsigned)stored, (unsigned)computed);
                return true;
            }
            image[0x15e] = stored;
            image[0x15f] = stored >> 8;
        }
    }
    if (stored != computed) {
        nrio_disk_panel("Header checksum mismatch",
                        "Check safe-replacement.nds.\nRebuild its header checksum\nor use a clean copy.\nNo changes made.", true);
        region_report("Header CRC %04X, expected %04X.\nNo NAND writes.\n",
                      (unsigned)stored, (unsigned)computed);
    } else {
        nrio_disk_panel("Invalid safe-mode layout",
                        "Check the ROM size and ARM\nsections. Use a compact ROM.\nNo changes made.", true);
        region_report("Invalid safe-mode ROM layout.\n");
    }
    return false;
}

// Prefer an explicit replacement. An unreadable or invalid override must
// never silently change which firmware is installed.
static uint8_t *safe_image_source(const char *root, size_t limit, size_t *length,
                                 uint8_t *snapshot, bool *bundled,
                                 const struct nrio_raw_info *manual, bool existing)
{
    *bundled = false;
    if (!root || !snapshot) return NULL;
    char path[56];
    struct stat st;
    int n = snprintf(path, sizeof(path), "%s/safe-replacement.nds", root);
    if (n < 0 || (size_t)n >= sizeof(path)) return NULL;
    if (!stat(path, &st)) return load_file(root, "safe-replacement.nds", limit, length);
    if (errno != ENOENT) {
        region_report("Cannot check safe-mode file.\n");
        return NULL;
    }

    // Conversion has already captured block 0. Manual installation must
    // take its own snapshot before inspecting the original boot records.
    unsigned pages=nrio_recovery_pages_per_block();
    if (manual && ((pages!=64 && pages!=128) ||
        manual->workspace_bytes!=pages*(PAGE+SPARE) ||
        !nrio_recovery_read_snapshot(0,snapshot,manual->workspace_bytes))) {
        region_report("Cannot read boot records.\nNo changes made.\n");
        return NULL;
    }
    enum { SIZE = 0x14600, ARM7 = 0x14200 };
    uint8_t *rom = SIZE <= limit ? malloc(SIZE) : NULL;
    if (!rom || !nrio_asset_expand(NRIO_ASSET_STAGE2, rom, SIZE) ||
        (nrio_update_crc32(UINT32_MAX, rom, SIZE) ^ UINT32_MAX) != 0x4d7f85f2u) {
        region_report("Check bundled safe mode.\n");
        free(rom);
        return NULL;
    }
    // Only the last handoff word varies between the two known ARM7 stubs.
    // Do not import executable bytes from spare or select by NAND ID.
    const uint8_t *boot = snapshot + PAGE + SPARE + PAGE;
    uint8_t corroborated[SPARE];
    // For replacement only, an existing mapped program can corroborate
    // two intact copies. Never use this exception for a new boot route.
    unsigned bad=existing && manual ? nrio_arm7_single_bit_copy(pages,snapshot,corroborated) : 0;
    if (bad) {
        region_report("ARM7 p%u differs by one bit.\nKeeping original spare data.\n", bad);
        boot=corroborated;
    }
    if (!nrio_safe_mode_handoff(boot) || memcmp(boot, rom + ARM7, 0x34) || (!bad && (
        memcmp(boot, boot + 3 * (PAGE + SPARE), 0x38) ||
        memcmp(boot, boot + 4 * (PAGE + SPARE), 0x38)))) {
        region_report("Unknown or conflicting ARM7\nboot records. No changes.\n");
        free(rom);
        return NULL;
    }
    // Same 56-byte ARM7 loop as the N-Card lab's dual-wait.s. Ignore only
    // bit 27 of the signal, so 1118027E and 1918027E both release the wait.
    // Keep the stock ARM9, literals and DSi relocation wrapper unchanged.
    put_word(rom + ARM7 + 0x1c, 0xe3c22302); // bic r2, r2, #0x08000000
    put_word(rom + ARM7 + 0x20, 0xe1510002); // cmp r1, r2
    put_word(rom + ARM7 + 0x24, 0x1afffffb); // bne poll
    put_word(rom + ARM7 + 0x28, 0xe510f02c); // ldr pc, [r0, #-44]
    put_word(rom + ARM7 + 0x34, 0x1118027e);
    put_word(rom + 0x68, 0);  // No banner in the compact asset.
    put_word(rom + 0x80, SIZE);
    uint8_t header[SECTOR], payload[SECTOR];
    nrio_relocate_safe_mode(rom, rom + ARM7, header, payload);
    memcpy(rom, header, SECTOR);
    memcpy(rom + ARM7, payload, SECTOR);
    if ((nrio_update_crc32(UINT32_MAX, rom, SIZE) ^ UINT32_MAX) != 0x007b460au) {
        region_report("Universal image check failed.\n");
        free(rom);
        return NULL;
    }
    *length = SIZE;
    *bundled = true;
    region_report("Bundled safe mode, ARM7 %08lX\n", (unsigned long)word(boot + 0x34));
    return rom;
}

/* Publish a new safe-mode route without writing over the active ROM. */
static void install_missing_safe(const char *root, const struct nrio_raw_info *info,
                                 uint8_t *snapshot, struct nrio_boot_rom primary)
{
    enum { FIRST = 0x20000, LIMIT = 0x40000, MAX_BYTES = LIMIT - FIRST };
    const uint32_t pages = nrio_recovery_pages_per_block();
    if (!root || (pages != 64 && pages != 128) ||
        !map_disjoint(NRIO_RAW_PRIMARY_TABLE, primary, info->sectors, FIRST, LIMIT)) {
        puts("Cannot verify a separate safe area.\nNo changes made.");
        return;
    }
    struct nrio_boot_rom secondary = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info->sectors);
    const bool has_secondary = recognized_map(secondary);
    if (secondary.kind == NRIO_BOOT_READ_ERROR ||
        (has_secondary && !map_disjoint(NRIO_RAW_SECONDARY_TABLE, secondary, info->sectors, FIRST, LIMIT))) {
        puts("Secondary boot map conflicts\nor could not be verified.");
        return;
    }

    size_t length;
    bool bundled;
    uint8_t *image = safe_image_source(root, MAX_BYTES, &length, snapshot, &bundled, info, false);
    uint8_t *table = malloc(NRIO_RAW_TABLE_BYTES), *before = malloc(MAX_BYTES);
    uint8_t *primary_before = malloc(NRIO_RAW_TABLE_BYTES);
    struct nrio_sector_patch *patches = malloc((MAX_BYTES + NRIO_RAW_TABLE_BYTES) / SECTOR * sizeof(*patches));
    if (!image || !table || !before || !primary_before || !patches) goto done;
    if (!prepare_safe_image(image, length)) goto done;
    uint32_t used = word(image + 0x80);
    uint32_t rom_sectors = (used + SECTOR - 1) / SECTOR;
    uint32_t count = 0;
    if (!nrio_recovery_read(FIRST / SECTOR, MAX_BYTES / SECTOR, before) ||
        !nrio_recovery_read(NRIO_RAW_PRIMARY_TABLE / SECTOR, NRIO_RAW_TABLE_BYTES / SECTOR, primary_before))
        goto done;

    /* Some bypassed carts still contain their old safe mode. Recognize only
       a contiguous stock/patched ARM7 handoff before replacing its bytes. */
    uint32_t old_size = 0;
    if (replacement_header(before, MAX_BYTES)) old_size = word(before + 0x80);
    else if (compact(before) && word(before + 0x80) >= SECTOR && word(before + 0x80) <= MAX_BYTES &&
             replacement_header(before, word(before + 0x80))) old_size = word(before + 0x80);
    if (old_size) {
        uint32_t arm7 = word(before + 0x30), dest = word(before + 0x38), bytes = word(before + 0x3c);
        const uint8_t *stub = before + arm7;
        if (!safe_mode_payload_word(stub, dest, bytes))
            old_size = 0;
    }
    /* Find a physical chunk for each logical 16 KiB chunk in order. An
       unrelated non-erased byte can only stay if it already matches the
       image. Bytes outside the ROM's declared size are never overlaid.
       Prefer the original contiguous placement whenever it fits. */
    uint32_t mapped[MAX_BYTES / MAP_BYTES];
    uint32_t next = 0, skipped = 0;
    for (uint32_t offset = 0; offset < used; offset += MAP_BYTES) {
        const uint32_t bytes = used - offset < MAP_BYTES ? used - offset : MAP_BYTES;
        while (next < MAX_BYTES) {
            bool writable = true;
            for (uint32_t i = 0; i < bytes; ++i)
                if (next + i >= old_size && before[next + i] != 0xff &&
                    before[next + i] != image[offset + i]) {
                    writable = false;
                    break;
                }
            if (writable) break;
            next += MAP_BYTES;
            ++skipped;
        }
        if (next == MAX_BYTES) {
            region_report("Not enough usable safe chunks.\nNeed %lu, found %lu.\nNo changes made.\n",
                          (unsigned long)((used + MAP_BYTES - 1) / MAP_BYTES),
                          (unsigned long)(offset / MAP_BYTES));
            goto done;
        }
        mapped[offset / MAP_BYTES] = next;
        next += MAP_BYTES;
    }

    uint8_t *padded = malloc(rom_sectors * SECTOR);
    if (!padded) goto done;
    for (uint32_t i = 0; i < rom_sectors; ++i) {
        const uint32_t logical = i * SECTOR;
        const uint32_t physical = mapped[logical / MAP_BYTES] + logical % MAP_BYTES;
        const uint32_t bytes = used - logical < SECTOR ? used - logical : SECTOR;
        memcpy(padded + logical, before + physical, SECTOR);
        memcpy(padded + logical, image + logical, bytes);
        patches[count++] = (struct nrio_sector_patch){(FIRST + physical) / SECTOR,
            padded + logical, before + physical};
    }

    memset(table, 0xff, NRIO_RAW_TABLE_BYTES);
    for (uint32_t offset = 0; offset < used; offset += MAP_BYTES)
        put_word(table + offset / MAP_BYTES * 4, FIRST + mapped[offset / MAP_BYTES]);
    for (uint32_t i = 0; i < NRIO_RAW_TABLE_BYTES / SECTOR; ++i)
        patches[count++] = (struct nrio_sector_patch){NRIO_RAW_PRIMARY_TABLE / SECTOR + i,
            table + i * SECTOR, primary_before + i * SECTOR};
    /* On 128-page NAND both regions share block 0 and must be
       rewritten together. On 64-page NAND publish the map last. */
    if (pages == 128) qsort(patches, count, sizeof(*patches), compare_patch);
    const char *warning = has_secondary
        ? "Direct boot will be replaced.\nSecondary firmware is kept."
        : "No usable secondary uDisk.\nNormal boot may need uDisk.\nOld ROM data is kept.";
    char placement_warning[144];
    if (skipped) {
        snprintf(placement_warning, sizeof(placement_warning), "Skipping %lu occupied chunk(s).\n%s",
                 (unsigned long)skipped, warning);
        warning = placement_warning;
    }
    run_plan(root, info, snapshot, patches, count, bundled ? "Install universal safe mode" : "Install missing safe mode", false,
             NULL, NULL, NULL, warning, PLAN_WRITE, NULL);
    free(padded);
done:
    free(patches);
    free(primary_before);
    free(before);
    free(table);
    free(image);
}

// Check the complete installed ROM before deciding that a manual
// request is already satisfied. No spare repair is needed for a no-op.
static bool installed_universal(const struct nrio_raw_info *info, const struct nrio_boot_rom *rom)
{
    if (rom->kind!=NRIO_BOOT_PATCHED || rom->size!=0x14600) return false;
    for (uint32_t off=0;off<rom->size;off+=MAP_BYTES) {
        uint32_t address;
        if (!read_mapping(NRIO_RAW_PRIMARY_TABLE,off,&address) || address!=rom->address+off)
            return false;
    }
    uint32_t crc;
    return nrio_boot_fingerprint(read_upgrade_sector,NULL,info->sectors,rom->address,rom->size,&crc)
           ==NRIO_BOOT_HASH_OK && crc==0x007b460au;
}

static void install_safe_replacement(const char *root, const struct nrio_raw_info *info,
                                     uint8_t *snapshot)
{
    struct nrio_boot_rom boot = nrio_inspect_primary_route(info->sectors);
    const bool mapped_compact = boot.kind == NRIO_BOOT_COMPACT &&
        boot.address >= 0x20000 && boot.address < SAFE_LIMIT;
    struct safe_layout layout = {.route = {.primary = boot}};
    if (mapped_compact && (!root || !snapshot)) {
        region_report("Need separate backup storage.\nNo changes made.\n");
        return;
    }
    if (!mapped_compact && boot.kind != NRIO_BOOT_STOCK && boot.kind != NRIO_BOOT_PATCHED) {
        if (recognized_map(boot) && boot.address != 0x20000)
            install_missing_safe(root, info, snapshot, boot);
        else
            region_report("Primary: %s.\nNo verified boot route.\n", nrio_boot_kind_name(boot.kind));
        return;
    }

    uint32_t stock_used = boot.size;
    if (stock_used < SECTOR || stock_used > SAFE_LIMIT) {
        region_report("%s\n", "Live safe ROM size is invalid.");
        return;
    }

    if (root && boot.handoff==NRIO_HANDOFF_DUAL) {
        char path[56];
        struct stat st;
        int n=snprintf(path,sizeof path,"%s/safe-replacement.nds",root);
        if (n>0 && (size_t)n<sizeof path && stat(path,&st) && errno==ENOENT &&
            installed_universal(info,&boot)) {
            nrio_disk_panel("Universal safe mode","Already installed and verified.\nNo changes made.",true);
            region_report("Universal safe mode verified. No writes.\n");
            return;
        }
    }

    size_t replacement_length = 0;
    bool bundled;
    uint8_t *replacement = safe_image_source(root, SAFE_LIMIT, &replacement_length,
                                             snapshot, &bundled, info, !mapped_compact);
    uint8_t *original = NULL, *expected = NULL, *desired = NULL;
    struct nrio_sector_patch *patches = NULL;
    if (!replacement) {
        nrio_disk_panel("Safe mode unchanged", "Check boot records and any\nnrioFiles/safe-replacement.nds\noverride. No changes made.", true);
        goto done;
    }
    if (!prepare_safe_image(replacement, replacement_length)) goto done;
    uint32_t used = word(replacement + 0x80);
    uint32_t mapped_blocks = (stock_used + MAP_BYTES - 1) / MAP_BYTES;
    if (mapped_compact && (word(replacement + 0x30) % SECTOR ||
        word(replacement + 0x20) % SECTOR)) {
        nrio_disk_panel("Safe mode unchanged", "ROM sections are misaligned.\nUse a compact safe-mode ROM.\nNo changes made.", true);
        region_report("Unaligned ROM sections.\n");
        goto done;
    }
    // An early DS-Linker declares five chunks but already maps a sixth
    // inside block 0. Never extend a map or infer space from NAND capacity.
    const bool growing = used > mapped_blocks * MAP_BYTES;
    const bool universal = used==0x14600 &&
        (nrio_update_crc32(UINT32_MAX,replacement,used)^UINT32_MAX)==0x007b460au;
    if (growing && (!universal || !root || !snapshot || mapped_compact ||
                    boot.kind!=NRIO_BOOT_PATCHED || boot.address!=0x20000 ||
                    mapped_blocks!=5 || nrio_recovery_pages_per_block()!=128)) {
        nrio_disk_panel("Safe mode unchanged", "Replacement is too large.\nUse a smaller compatible ROM.\nNo changes made.", true);
        region_report("%s\n", "Replacement exceeds the live\nROM's verified mapping.");
        goto done;
    }

    if (growing) mapped_blocks=(used+MAP_BYTES-1)/MAP_BYTES;
    const bool check_layout=mapped_compact || growing;
    layout.mapped_count=mapped_blocks;
    uint32_t *mapped = layout.route.primary_map;
    for (uint32_t i = 0; i < mapped_blocks; ++i) {
        uint32_t address;
        if (!read_mapping(NRIO_RAW_PRIMARY_TABLE, i * MAP_BYTES, &address) ||
            !full_map_entry(address, info->sectors) ||
            (growing && address != 0x20000+i*MAP_BYTES) ||
            (mapped_compact && (address < 0x20000 || address >= SAFE_LIMIT)) ||
            address < 0x18000 || (address >= NRIO_RAW_SECONDARY_TABLE && address < 0x50000)) {
            nrio_disk_panel("Safe mode unchanged", "The ROM map leaves the\nsafe-mode area. Run Check Cart.\nNo changes made.", true);
            region_report("Unsafe primary map entry %lu.\n", (unsigned long)i);
            goto done;
        }
        for (uint32_t prior = 0; prior < i; ++prior) {
            if (mapped[prior] == address) {
                nrio_disk_panel("Safe mode unchanged", "Two ROM sections share space.\nRun Check Cart. No writes.", true);
                region_report("%s\n", "Primary map reuses a block.");
                goto done;
            }
        }
        mapped[i] = address;
    }

    if (check_layout && !compact_layout(&layout, info->sectors, &layout.secondary_crc)) {
        nrio_disk_panel("Safe mode unchanged", "Cannot separate safe mode\nfrom the second boot route.\nRun Check Cart. No writes.", true);
        region_report("Secondary layout not verified.\n");
        goto done;
    }
    /* A candidate may grow within its final mapped chunk. Do not claim a
       chunk also referenced by the secondary boot route. */
    struct nrio_boot_rom secondary = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info->sectors);
    if (secondary.kind == NRIO_BOOT_READ_ERROR ||
        (secondary.size > NRIO_RAW_TABLE_BYTES / 4 * MAP_BYTES)) {
        region_report("%s\n", "Could not verify secondary map.");
        goto done;
    }
    for (uint32_t offset = 0; offset < secondary.size; offset += MAP_BYTES) {
        uint32_t address;
        if (!read_mapping(NRIO_RAW_SECONDARY_TABLE, offset, &address) ||
            !full_map_entry(address, info->sectors)) {
            region_report("%s\n", "Invalid secondary boot map.");
            goto done;
        }
        for (uint32_t i = 0; i < mapped_blocks; ++i) {
            if (mapped[i] == address) {
                region_report("%s\n", "The two boot maps overlap.");
                goto done;
            }
        }
    }

    /* The current mapped ROM is the baseline. A previous SD dump may
       predate a patch or belong to another cart. Never use it here. */
    region_report("%s\n", "Reading current safe ROM.");
    original = read_original_rom(mapped, stock_used);
    if (!original) goto done;
    if (!replacement_header(original, stock_used) || word(original + 0x80) != stock_used) {
        region_report("%s\n", "Live safe ROM header is invalid.");
        goto done;
    }

    uint32_t edit_sectors = (used + SECTOR - 1) / SECTOR;
    uint32_t verify_bytes = stock_used > used ? stock_used : used;
    expected = malloc(edit_sectors * SECTOR);
    desired = malloc(edit_sectors * SECTOR);
    patches = malloc(edit_sectors * sizeof(*patches));
    if (!expected || !desired || !patches) {
        region_report("%s\n", "Could not allocate ROM buffers.");
        goto done;
    }
    bool occupied=false;
    uint32_t tail_crc=UINT32_MAX;
    uint32_t count = 0;
    for (uint32_t offset = 0; offset < verify_bytes; offset += SECTOR) {
        uint8_t live[SECTOR];
        uint32_t lba = (mapped[offset / MAP_BYTES] + offset % MAP_BYTES) / SECTOR;
        uint32_t original_bytes = offset < stock_used ? stock_used - offset : 0;
        if (original_bytes > SECTOR) original_bytes = SECTOR;
        if (!nrio_recovery_read(lba, 1, live) ||
            (original_bytes && memcmp(live, original + offset, original_bytes))) {
            region_report("Live reread failed or changed\nat ROM offset 0x%08lX.\n", (unsigned long)offset);
            goto done;
        }
        if (offset >= used) continue;
        uint32_t bytes = used - offset < SECTOR ? used - offset : SECTOR;
        if (check_layout && bytes>original_bytes) {
            const uint8_t *tail=live+original_bytes;
            unsigned extra=bytes-original_bytes;
            tail_crc=nrio_update_crc32(tail_crc,tail,extra);
            if (!blank(tail,extra) && memcmp(tail,replacement+offset+original_bytes,extra))
                occupied=true;
        }
        if (!memcmp(live, replacement + offset, bytes)) continue;
        memcpy(expected + count * SECTOR, live, SECTOR);
        memcpy(desired + count * SECTOR, live, SECTOR);
        memcpy(desired + count * SECTOR, replacement + offset, bytes);
        patches[count] = (struct nrio_sector_patch){lba, desired + count * SECTOR,
                                                     expected + count * SECTOR};
        ++count;
    }
    // The archived 1118027E image retains 1,984 bytes from an older ROM.
    // Check both the entire live ROM and exactly the bytes to be replaced.
    // Never accept arbitrary nonblank padding or touch the later banner.
    if (occupied && !(growing && stock_used==0x13e40 && boot.handoff==0x1118027e &&
            (nrio_update_crc32(UINT32_MAX,original,stock_used)^UINT32_MAX)==0xc6701df2u &&
            (tail_crc^UINT32_MAX)==0x544ae7a3u)) {
        nrio_disk_panel("Safe mode unchanged","Extra space contains data.\nUse a smaller ROM. No writes.",true);
        region_report("Occupied safe-mode padding.\n");
        goto done;
    }
    /* Diagnose cross-revision boot risk on the confirmation screen.
       A successful ROM write does not test the uDisk handoff. */
    char handoff_note[120];
    const char *warning = NULL;
    uint32_t dest = word(replacement + 0x38);
    uint32_t incoming = safe_mode_payload_word(replacement + word(replacement + 0x30),
                                               dest, word(replacement + 0x3c));
    if (growing) {
        warning = "Uses six mapped chunks.\nARM9 changes. Boot untested.\nKeep the block 0 backup.";
    } else if (mapped_compact) {
        warning = "Replacing compact safe mode.\nBoot compatibility untested.\nKeep the block backup.\nUse B if unsure.";
    } else if (!incoming) {
        warning = "Replacement handoff unknown.\nBoot compatibility unverified.";
    } else if (boot.handoff == NRIO_HANDOFF_DUAL && incoming != NRIO_HANDOFF_DUAL) {
        warning = "Replacing universal safe mode.\nCheck the cart's ARM7 signal.\nuDisk may not boot.";
    } else if (incoming != NRIO_HANDOFF_DUAL && incoming != boot.handoff) {
        snprintf(handoff_note, sizeof(handoff_note),
                 "ARM7 handoff differs.\n%08lX -> %08lX\nuDisk may not boot.",
                 (unsigned long)boot.handoff, (unsigned long)incoming);
        warning = handoff_note;
    } else {
        uint32_t old_arm9 = word(original + 0x2c), new_arm9 = word(replacement + 0x2c);
        if (old_arm9 != new_arm9 ||
            memcmp(original + word(original + 0x20), replacement + word(replacement + 0x20), old_arm9))
            warning = "Replacement ARM9 differs.\nUse this cart's own ROM if\nuDisk boot is untested.";
    }
    qsort(patches, count, sizeof(*patches), compare_patch);
    free(original);
    original = NULL;
    free(replacement);
    replacement = NULL;
    run_plan(root, info, snapshot, patches, count, bundled ? "Install universal safe mode" : "Install safe-mode replacement",
             !check_layout, NULL, NULL, NULL, warning, PLAN_WRITE, check_layout ? &layout : NULL);

done:
    free(patches);
    free(desired);
    free(expected);
    free(replacement);
    free(original);
}

/* Match the installed executable through the live map, not just its
   header. Read only within the early allocations, allowing skipped blocks. */
static const struct boot_payload_range *bypass_source_payload(const struct nrio_raw_info *info,
                                                               const uint8_t *table, bool allow_capture_padding)
{
    uint8_t sector[SECTOR];
    if (!nrio_recovery_read(NRIO_RAW_SECONDARY_TABLE / SECTOR - 1, 1, sector) ||
        !memcmp(sector + SECTOR - 4, "QAFE", 4)) return NULL;
    for (uint32_t offset = 0; offset < NRIO_RAW_TABLE_BYTES; offset += SECTOR) {
        if (!nrio_recovery_read((NRIO_RAW_SECONDARY_TABLE + offset) / SECTOR, 1, sector) ||
            memcmp(table + offset, sector, SECTOR)) return NULL;
    }

    uint32_t first = word(table);
    if (first < UDISK_PAYLOAD_NAND_OFFSET || first >= 0x200000 ||
        !full_map_entry(first, info->sectors) ||
        !nrio_recovery_read(first / SECTOR, 1, sector) || !compact(sector)) return NULL;
    const struct boot_payload_range *payload = known_xulu_header(sector);
    if (!payload && (nrio_update_crc32(UINT32_MAX, sector, SECTOR) ^ UINT32_MAX) == stock_payload.header_crc &&
        nrio_udisk_classify(read_upgrade_sector, NULL, info->sectors) == NRIO_UDISK_LAYOUT_STOCK_145)
        payload = &stock_payload;
    if (!payload) return NULL;

    uint32_t crc = UINT32_MAX, previous = 0;
    for (uint32_t offset = 0; offset < payload->bytes; offset += MAP_BYTES) {
        uint32_t address = word(table + offset / MAP_BYTES * 4);
        if (address < UDISK_PAYLOAD_NAND_OFFSET || address >= 0x200000 ||
            address <= previous || !full_map_entry(address, info->sectors)) return NULL;
        previous = address;
        for (unsigned j = 0; j < MAP_BYTES && offset + j < payload->bytes; j += SECTOR) {
            if (!nrio_recovery_read((address + j) / SECTOR, 1, sector)) return NULL;
            unsigned bytes = payload->bytes - offset - j;
            crc = nrio_update_crc32(crc, sector, bytes < SECTOR ? bytes : SECTOR);
        }
    }
    crc ^= UINT32_MAX;
    if (crc == payload->image_crc) return payload;
    /* The captured Fire16 differs by one padding bit. This exception is
       limited to redirecting the boot table, not rewriting the runtime. */
    if (allow_capture_padding && payload == &stock_payload && crc == fire16_payload.image_crc &&
        nrio_identify_udisk_capture(read_upgrade_sector, NULL, info->sectors) == NRIO_UDISK_CAPTURE_FIRE16)
        return &fire16_payload;
    return NULL;
}

void nrio_bypass_safe_mode(const char *root, const struct nrio_raw_info *info,
                           uint8_t *snapshot, nrio_block0_saver save)
{
    enum { TABLE_SECTORS = NRIO_RAW_TABLE_BYTES / SECTOR, PRIMARY_LBA = NRIO_RAW_PRIMARY_TABLE / SECTOR };
    uint8_t *table = malloc(NRIO_RAW_TABLE_BYTES);
    struct nrio_sector_patch *patch = malloc(TABLE_SECTORS * sizeof(*patch));
    if (!root || !save) {
        puts("Need independent backup storage.");
        goto done;
    }
    if (!table || !patch) { puts("Could not allocate table plan."); goto done; }

    struct nrio_boot_rom primary = nrio_inspect_boot(NRIO_RAW_PRIMARY_TABLE, info->sectors);
    if (primary.kind != NRIO_BOOT_STOCK && primary.kind != NRIO_BOOT_PATCHED &&
        primary.kind != NRIO_BOOT_UDISK && primary.kind != NRIO_BOOT_XULU) {
        puts("Primary safe mode unrecognized.\nNo changes made.");
        goto done;
    }

    puts("Checking mapped boot firmware...");
    const struct boot_payload_range *payload =
        nrio_recovery_read(NRIO_RAW_SECONDARY_TABLE / SECTOR, TABLE_SECTORS, table)
        ? bypass_source_payload(info, table, true) : NULL;
    if (!payload) {
        puts("Boot firmware unrecognized\nor unreadable. No changes made.");
        goto done;
    }
    if (!nrio_recovery_read_snapshot(0, snapshot, info->workspace_bytes)) {
        puts("Could not read boot block.");
        report_region_write_error();
        goto done;
    }

    /* Match the main boot header rule used by Restore block 0. */
    const uint8_t *header = snapshot + 2 * SECTOR;
    if (memcmp(header, "DSGB", 4) || memcmp(header + 0x0c, "DSGB", 4)) {
        puts("Boot backup would not be\nrestorable. No changes made.");
        goto done;
    }

    uint32_t count = 0;
    for (uint32_t i = 0; i < TABLE_SECTORS; ++i) {
        uint32_t lba = PRIMARY_LBA + i;
        const uint8_t *expected = snapshot + (lba / (PAGE / SECTOR)) * (PAGE + SPARE) +
                                 lba % (PAGE / SECTOR) * SECTOR;
        const uint8_t *source = table + i * SECTOR;
        if (memcmp(expected, source, SECTOR))
            patch[count++] = (struct nrio_sector_patch){lba, source, expected};
    }
    if (!count) { printf("Already boots %s.\n", payload->label); goto done; }
    if (primary.kind == NRIO_BOOT_UDISK || primary.kind == NRIO_BOOT_XULU) {
        puts("Already routes to another map.\nNo changes made.");
        goto done;
    }
    if (!nrio_recovery_patch_snapshot(0, snapshot, patch, count, false, false)) {
        puts("Boot block preflight failed.");
        report_region_write_error();
        goto done;
    }
    if (!save(root, info, snapshot)) {
        puts("Could not save block 0 backup.");
        goto done;
    }
    nrio_region_screen("Bypass safe mode");
    printf("Boot %s directly.\n", payload->label);
    puts("Safe-mode ROM is not erased.\nUse Restore block 0 to undo.");
    if (!nrio_confirm_write()) { puts("Cancelled before write."); goto done; }
    nrio_region_screen("Rechecking boot map");
    if (bypass_source_payload(info, table, true) != payload) {
        puts("Source map or firmware changed.\nNo changes made.");
        goto done;
    }
    nrio_region_screen("Writing boot block");
    if (!nrio_recovery_patch_snapshot(0, snapshot, patch, count, true, false)) {
        report_region_write_error();
        goto done;
    }
    nrio_region_screen("Write complete");
    puts("Primary table verified.\nRestart to test direct boot.\nKeep your block 0 backup.");

done:
    free(patch);
    free(table);
}

/* Archive recognition is intentionally not enough to flash. Require
   the whole archived image, a standard contiguous map, and a known
   footer. The current app builds the canonical map independently. */
static bool verify_archive_source(const struct nrio_raw_info *info,
                                   const struct nrio_udisk_archive *archive, bool local, const uint8_t *map,
                                   uint8_t *snapshot)
{
    uint8_t sector[SECTOR];
    if (!archive || !archive->image_crc[0] ||
        (!local && nrio_identify_archived_udisk(read_upgrade_sector, NULL, info->sectors,
                                    NRIO_RAW_SECONDARY_TABLE) != archive))
        return false;
    for (uint32_t offset = 0; offset < UDISK_ALLOCATION_BYTES; offset += SECTOR) {
        if (!nrio_recovery_read((NRIO_RAW_SECONDARY_TABLE + offset) / SECTOR, 1, sector))
            return false;
        if (offset == UDISK_ALLOCATION_BYTES - SECTOR && sector[SECTOR - 8] == 2)
            sector[SECTOR - 8] = 3; /* Earlier stock writer uses the same footer with revision 2. */
        if (memcmp(sector, map + offset, SECTOR)) return false;
    }

    uint32_t crc = UINT32_MAX;
    const uint32_t bytes = archive->wrapped ? archive->bytes : UDISK_BYTES;
    const uint32_t old_extent = (bytes + UDISK_ALLOCATION_BYTES - 1) /
                                UDISK_ALLOCATION_BYTES * UDISK_ALLOCATION_BYTES;
    if (old_extent < UDISK_BYTES) {
        /* An unmapped block is not necessarily free. Check both main
           and spare bytes before taking the extra space for 1.45. */
        const uint32_t pages = nrio_recovery_pages_per_block();
        const uint32_t block_bytes = pages * PAGE;
        if ((pages != 64 && pages != 128) || old_extent % block_bytes || UDISK_BYTES % block_bytes)
            return false;
        for (uint32_t offset = old_extent; offset < UDISK_BYTES; offset += block_bytes) {
            if (!nrio_recovery_read_snapshot((UDISK_PAYLOAD_NAND_OFFSET + offset) / SECTOR,
                                              snapshot, info->workspace_bytes) ||
                !blank(snapshot, pages * (PAGE + SPARE)))
                return false;
        }
    }
    for (uint32_t offset = 0; offset < bytes; offset += SECTOR) {
        if (!nrio_recovery_read((UDISK_PAYLOAD_NAND_OFFSET + offset) / SECTOR, 1, sector))
            return false;
        const uint32_t used = bytes - offset < SECTOR ? bytes - offset : SECTOR;
        crc = nrio_update_crc32(crc, sector, used);
    }
    crc ^= UINT32_MAX;
    for (unsigned i = 0; i < sizeof(archive->image_crc) / sizeof(*archive->image_crc); ++i)
        if (archive->image_crc[i] && crc == archive->image_crc[i]) return true;
    return false;
}

// The same complete padded images qualify for updates and stock return.
static const char *xuludisk_release(uint32_t crc)
{
    switch (crc) {
    case NRIO_XULUDISK_CRC: return NRIO_XULUDISK_NAME;
    case NRIO_XULUDISK_PREVIOUS_CRC: return NRIO_XULUDISK_PREVIOUS_NAME;
    case 0xf1d2e5fb: return "XuluDisk 0.6.1 (ba1cd599)";
    case 0xd291c7d4: return "XuluDisk 0.6 (00aa2a77)";
    case 0x5d012065: return "XuluDisk 0.5.5 (cc1e3ba8)";
    case 0x41c2b72b: return "XuluDisk 0.5.4 (ad830c8b)";
    case 0x740225e4: return "XuluDisk 0.5.3 (c0555480)";
    case 0xa1a0e327: return "XuluDisk 0.5.2 (035e6b58)";
    case 0xcc197be6: return "XuluDisk 0.5.1 (4b4ef64b)";
    case 0x43b78eae: return "XuluDisk 0.5 (702f5955)";
    case 0xdc59f0c4: return "XuluDisk 0.4.1 (5b38b2ce)";
    case 0x4eb833b7: return "XuluDisk 0.4 (e935e975)";
    case 0xc2795ef7: return "XuluDisk 0.4 (1fbff4c0)";
    case 0xea67783d: return "XuluDisk 0.4 (6a9f7d79)";
    case 0x1818c963:
    case 0x437e9ec8: return "XuluDisk 0.3";
    default: return NULL;
    }
}

static bool linker_boot(const struct nrio_raw_info *info, struct nrio_boot_rom primary,
                        struct nrio_boot_rom secondary)
{
    return legacy_geometry(info) && primary.address==0x20000 &&
           (primary.size==0x14e40 || (primary.size==0x14600 && primary.handoff==NRIO_HANDOFF_DUAL)) &&
           primary.arm7_address==0x34200 &&
           secondary.address==UDISK_PAYLOAD_NAND_OFFSET;
}

// The DS-Linker wrapper can coexist with either its original safe ROM
// or the universal replacement. Check the whole replacement, not just
// its handoff word, before offering the missing-filesystem recovery path.
static bool linker_primary(const struct nrio_raw_info *info, const struct nrio_boot_rom *rom)
{
    if (rom->handoff != NRIO_HANDOFF_DUAL) {
        struct nrio_safe_mode_identity id;
        return rom->size==0x14e40 && nrio_safe_mode_identity(info->sectors,rom,&id) &&
               id.arm9_crc==0x903b7b00;
    }
    return installed_universal(info,rom);
}

static bool linker_route(const struct nrio_raw_info *info, struct nrio_boot_rom primary,
                         struct nrio_boot_rom secondary)
{
    return linker_boot(info,primary,secondary) && secondary.kind==NRIO_BOOT_UNKNOWN &&
           secondary.size==0;
}

enum nrio_setup_target nrio_setup_target_for(const struct nrio_raw_info *info)
{
    struct nrio_boot_rom first=nrio_inspect_boot(NRIO_RAW_PRIMARY_TABLE,info->sectors);
    struct nrio_boot_rom second=nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE,info->sectors);
    if (first.kind!=NRIO_BOOT_STOCK && first.kind!=NRIO_BOOT_PATCHED) return NRIO_SETUP_UNKNOWN;
    if (second.kind==NRIO_BOOT_READ_ERROR || second.kind==NRIO_BOOT_SKIPPED)
        return NRIO_SETUP_UNKNOWN;
    const bool patch=first.kind==NRIO_BOOT_STOCK && isDSiMode();
    enum nrio_udisk_layout layout=nrio_udisk_classify(read_upgrade_sector,NULL,info->sectors);
    if (layout==NRIO_UDISK_LAYOUT_READ_ERROR) return NRIO_SETUP_UNKNOWN;
    if (layout==NRIO_UDISK_LAYOUT_LEGACY_123) return patch?NRIO_SETUP_PATCH:NRIO_SETUP_STOCK;
    uint32_t map,crc;
    if (linker_route(info,first,second)) {
        if (!disk_map(info,&map) || map!=LINKER_MAP || !disk_source(info,false,&crc) ||
            crc!=LINKER_PREFIX || !linker_primary(info,&first)) return NRIO_SETUP_UNKNOWN;
        return patch?NRIO_SETUP_PATCH:NRIO_SETUP_LINKER;
    }
    bool marked;
    if (second.address==UDISK_PAYLOAD_NAND_OFFSET &&
        (second.kind==NRIO_BOOT_COMPACT || second.kind==NRIO_BOOT_UDISK) &&
        inspect_disk_map(info,&map,NULL,second.kind==NRIO_BOOT_COMPACT) &&
        inspect_disk_source(info,false,&crc,&marked)) {
        if (second.kind==NRIO_BOOT_COMPACT && (marked || xuludisk_release(crc)))
            return NRIO_SETUP_FORMAT;
        if (second.kind==NRIO_BOOT_UDISK && layout==NRIO_UDISK_LAYOUT_STOCK_145 &&
            (crc==stock_payload.image_crc || crc==fire16_payload.image_crc))
            return NRIO_SETUP_FORMAT;
    }
    if (layout==NRIO_UDISK_LAYOUT_UNKNOWN && second.kind==NRIO_BOOT_UNKNOWN) {
        const struct nrio_udisk_archive *archive=nrio_identify_archived_udisk(
            read_upgrade_sector,NULL,info->sectors,NRIO_RAW_SECONDARY_TABLE);
        if (archive && archive->wrapped && archive->image_crc[0])
            return patch?NRIO_SETUP_PATCH:NRIO_SETUP_STOCK;
    }
    return NRIO_SETUP_UNKNOWN;
}

static bool compact_boot_area(struct nrio_boot_rom rom)
{
    return rom.kind == NRIO_BOOT_COMPACT && rom.address >= 0x20000 &&
           rom.address < SAFE_LIMIT && rom.size && rom.size <= SAFE_LIMIT - 0x20000;
}

static bool pin_compact_primary(struct verified_source *route, const struct nrio_raw_info *info,
                                uint8_t *snapshot)
{
    uint8_t header[SECTOR];
    if (!compact_boot_area(route->primary)) return false;
    for (unsigned i = 0; i * MAP_BYTES < route->primary.size; ++i) {
        if (route->primary_map[i] < 0x20000 || route->primary_map[i] >= SAFE_LIMIT) return false;
        for (unsigned j = 0; j < i; ++j)
            if (route->primary_map[j] == route->primary_map[i]) return false;
    }
    return boot_snapshot(info, snapshot, &route->boot_crc) &&
           nrio_recovery_read(route->primary.address/SECTOR, 1, header) &&
           word(header + 0x80) == route->primary.size && replacement_header(header, route->primary.size) &&
           same_primary_route(route, info->sectors) && unchanged_boot(route, info, snapshot);
}

static bool install_stock_udisk(const char *root, const struct nrio_raw_info *info,
                                uint8_t *snapshot, bool bios)
{
    bool ok = false;
    struct nrio_boot_rom primary = nrio_inspect_boot(NRIO_RAW_PRIMARY_TABLE, info->sectors);
    struct nrio_boot_rom secondary = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info->sectors);
    enum nrio_udisk_layout layout = bios
        ? nrio_udisk_classify(read_upgrade_sector, NULL, info->sectors) : NRIO_UDISK_LAYOUT_UNKNOWN;
    bool known_safe_mode = primary.kind == NRIO_BOOT_STOCK || primary.kind == NRIO_BOOT_PATCHED;
    if (layout == NRIO_UDISK_LAYOUT_READ_ERROR) {
        region_report("%s\n", "Cannot read uDisk layout.\nNo changes made.");
        return false;
    }
    if (layout == NRIO_UDISK_LAYOUT_STOCK_145 &&
        (known_safe_mode || (primary.kind == NRIO_BOOT_UDISK && primary.address == secondary.address))) {
        region_report("%s\n", "Stock uDisk 1.45 detected.\nNo upgrade needed.");
        return false;
    }
    if (primary.kind == NRIO_BOOT_UDISK || primary.kind == NRIO_BOOT_XULU) {
        region_report("%s\n", "Cart boots firmware directly.\nRestore its safe-mode route\nbefore replacing hidden code.");
        return false;
    }
    const bool compact_primary = bios && compact_boot_area(primary);
    if (!known_safe_mode && !compact_primary) {
        region_report("%s\n", "Primary safe-mode route\ncould not be verified.");
        return false;
    }
    bool replace_xulu = bios && secondary.kind == NRIO_BOOT_XULU;
    const struct nrio_udisk_archive *archive = NULL;
    if (bios && layout != NRIO_UDISK_LAYOUT_LEGACY_123 &&
        (secondary.kind == NRIO_BOOT_COMPACT || secondary.kind == NRIO_BOOT_UNKNOWN)) {
        archive = nrio_identify_archived_udisk(read_upgrade_sector, NULL, info->sectors,
                                                NRIO_RAW_SECONDARY_TABLE);
        if (archive && !archive->image_crc[0]) archive = NULL;
    }
    struct nrio_udisk_archive local = {"XuluDisk local build", secondary.size, false, {0}};
    if (bios && !archive && layout != NRIO_UDISK_LAYOUT_LEGACY_123 &&
        secondary.kind == NRIO_BOOT_COMPACT && secondary.address == UDISK_PAYLOAD_NAND_OFFSET) {
        bool marked;
        if (inspect_disk_source(info, false, &local.image_crc[0], &marked) && marked)
            archive = &local;
    }
    const bool xulu_disk = archive && !archive->wrapped &&
                           (archive == &local || xuludisk_release(archive->image_crc[0]));
    if (compact_primary && !xulu_disk) {
        nrio_disk_panel("Stock return unavailable", "Cannot verify XuluDisk here.\nRun Check Cart. No writes.", true);
        return false;
    }
    if (archive && !root) {
        region_report("%s\n", "Need SD or Slot-2 for backup.");
        return false;
    }
    if (!replace_xulu && !archive && secondary.kind != NRIO_BOOT_UDISK && secondary.kind != NRIO_BOOT_UNKNOWN &&
        secondary.kind != NRIO_BOOT_ERASED) {
        region_report("%s\n", "Secondary firmware unrecognized.\nNo changes made.");
        return false;
    }
    const uint32_t pages = nrio_recovery_pages_per_block();
    if (bios && isDSiMode() && primary.kind == NRIO_BOOT_STOCK) {
        region_report("%s\n", "On DSi, patch this cart's\nsafe mode before upgrading.");
        return false;
    }
    if (bios && !replace_xulu && !archive && (layout != NRIO_UDISK_LAYOUT_LEGACY_123 ||
                                  !legacy_geometry(info))) {
        region_report("%s\n", "Need a verified stock uDisk\nor hidden XuluMenu layout.");
        return false;
    }
    if (pages != 64 && pages != 128) {
        region_report("%s\n", "Unsupported NAND geometry.");
        return false;
    }
    if (bios && !replace_xulu && !archive) region_report("%s\n", "Recognized legacy 1.23 map.");

    uint8_t *map = NULL, *payload = NULL, *source_table = NULL, *archive_map = NULL;
    struct nrio_sector_patch *patches = NULL;
    struct verified_source source = {.primary = primary};
    if (replace_xulu) {
        source_table = malloc(NRIO_RAW_TABLE_BYTES);
        if (!source_table ||
            !nrio_recovery_read(NRIO_RAW_SECONDARY_TABLE / SECTOR,
                                 NRIO_RAW_TABLE_BYTES / SECTOR, source_table) ||
            !(source.payload = bypass_source_payload(info, source_table, false)) ||
            source.payload == &stock_payload) {
            region_report("%s\n", "Installed XuluMenu failed\nverification. No changes made.");
            goto done;
        }
        source.table = source_table;
        region_report("Verified hidden %s.\n", source.payload->label);
    }
    const uint32_t block_sectors = nrio_recovery_pages_per_block() * PAGE / SECTOR;
    payload = malloc(block_sectors * SECTOR);
    if (!payload) {
        region_report("%s\n", "Not enough RAM for uDisk block.");
        goto done;
    }
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < NRIO_ASSET_UDISK_CHUNKS; ++i) {
        if (!nrio_asset_expand(NRIO_ASSET_UDISK_0 + i, payload, UDISK_ALLOCATION_BYTES)) {
            region_report("%s\n", "Stock 1.45 data missing or bad.");
            goto done;
        }
        crc = nrio_update_crc32(crc, payload, UDISK_ALLOCATION_BYTES);
    }
    if ((crc ^ UINT32_MAX) != 0x3dbef02e) {
        region_report("%s\n", "Wrong stock uDisk payload.");
        goto done;
    }
    region_report("%s\n", "Using built-in 1.45 data.");

    if (primary.size > SAFE_LIMIT) {
        region_report("%s\n", "Primary safe mode too large.");
        goto done;
    }
    for (uint32_t offset = 0; offset < primary.size; offset += MAP_BYTES) {
        uint32_t address;
        if (!read_mapping(NRIO_RAW_PRIMARY_TABLE, offset, &address) ||
            !full_map_entry(address, info->sectors) || address >= NRIO_RAW_SECONDARY_TABLE) {
            region_report("%s\n", "Primary safe mode leaves its\nverified early NAND region.");
            goto done;
        }
        source.primary_map[offset / MAP_BYTES] = address;
    }

    bool stock_map = true, empty_map = true;
    uint8_t sector[SECTOR];
    for (uint32_t offset = 0; offset < NRIO_RAW_TABLE_BYTES; offset += SECTOR) {
        if (!nrio_recovery_read((NRIO_RAW_SECONDARY_TABLE + offset) / SECTOR, 1, sector)) {
            region_report("%s\n", "Could not read secondary map.");
            goto done;
        }
        empty_map &= blank(sector, SECTOR);
        for (uint32_t i = 0; i < SECTOR && (offset + i) / 4 < UDISK_BYTES / MAP_BYTES; i += 4)
            stock_map &= word(sector + i) == UDISK_PAYLOAD_NAND_OFFSET + (offset + i) / 4 * MAP_BYTES;
    }
    if (!archive && !stock_map && !empty_map) {
        region_report("%s\n", replace_xulu
            ? "XuluMenu map is fragmented.\nStock replacement needs the\nstandard contiguous layout."
            : "Secondary map is neither stock\ncontiguous nor fully erased.");
        goto done;
    }

    /* An erased map cannot establish ownership of nonblank NAND. Check the
       entire intended stock write extent before making a plan. */
    if (empty_map) {
        for (uint32_t offset = 0; offset < UDISK_BYTES; offset += SECTOR) {
            if ((offset % UDISK_ALLOCATION_BYTES == 0 &&
                 !nrio_asset_expand(NRIO_ASSET_UDISK_0 + offset / UDISK_ALLOCATION_BYTES,
                                    payload, UDISK_ALLOCATION_BYTES)) ||
                !nrio_recovery_read((UDISK_PAYLOAD_NAND_OFFSET + offset) / SECTOR, 1, sector) ||
                (!blank(sector, SECTOR) && memcmp(sector, payload + offset % UDISK_ALLOCATION_BYTES, SECTOR))) {
                region_report("%s\n", "Unmapped uDisk area has\nother data or cannot be read.");
                goto done;
            }
        }
    }

    map = malloc(UDISK_ALLOCATION_BYTES);
    const uint32_t payload_sectors = UDISK_BYTES / SECTOR;
    const uint32_t map_sectors = UDISK_ALLOCATION_BYTES / SECTOR;
    patches = malloc((payload_sectors + map_sectors) * sizeof(*patches));
    if (!map || !patches) {
        region_report("%s\n", "Could not allocate uDisk plan.");
        goto done;
    }
    // Reuse a verified, noncanonical table in both directions. Rebuilding
    // a shorter stock table could discard the cart's additional mappings.
    if (xulu_disk) {
        source.local_disk = archive == &local;
        uint32_t live, map_crc;
        const bool mapped = disk_map(info, &map_crc);
        if (compact_primary || (mapped && map_crc != STANDARD_DISK_MAP)) {
            source.compact_primary = compact_primary;
            source.preserve_map = true;
            source.archive = archive;
            if (!mapped || secondary.address != UDISK_PAYLOAD_NAND_OFFSET ||
                secondary.kind != NRIO_BOOT_COMPACT ||
                (compact_primary && !pin_compact_primary(&source, info, snapshot)) ||
                !disk_source(info, false, &live) || live != archive->image_crc[0]) {
                nrio_disk_panel("Stock return stopped", "Cannot verify firmware or map.\nRun Check Cart. No writes.", true);
                goto done;
            }
            source.map_crc = map_crc;
            for (uint32_t i = 0; i < payload_sectors; ++i) {
                uint32_t pos = (i + block_sectors) % payload_sectors;
                patches[i] = (struct nrio_sector_patch){UDISK_PAYLOAD_NAND_OFFSET / SECTOR + pos,
                    payload + (pos % block_sectors) * SECTOR, NULL};
            }
            ok = run_plan(root, info, snapshot, patches, payload_sectors, "Return to stock uDisk",
                     false, payload, &source, NULL, "Preserve both boot maps.\nWrite stock uDisk 1.45 only.",
                     PLAN_WRITE, NULL);
            goto done;
        }
    }
    uint32_t allocations[UDISK_ALLOCATION_COUNT];
    for (unsigned i = 0; i < UDISK_ALLOCATION_COUNT; ++i)
        allocations[i] = i < UDISK_BYTES / UDISK_ALLOCATION_BYTES
            ? UDISK_PAYLOAD_NAND_OFFSET + i * UDISK_ALLOCATION_BYTES : UINT32_MAX;
    udisk_build_secondary_chunk(allocations, map);
    if (archive) {
        const uint8_t *expected = map;
        if (archive->wrapped) {
            archive_map = malloc(UDISK_ALLOCATION_BYTES);
            if (!archive_map) goto done;
            const uint32_t old = (archive->bytes + UDISK_ALLOCATION_BYTES - 1) / UDISK_ALLOCATION_BYTES;
            if (!old || old > UDISK_ALLOCATION_COUNT) goto done;
            for (unsigned i = 0; i < UDISK_ALLOCATION_COUNT; ++i)
                allocations[i] = i < old ? UDISK_PAYLOAD_NAND_OFFSET + i * UDISK_ALLOCATION_BYTES
                                        : UINT32_MAX;
            udisk_build_secondary_chunk(allocations, archive_map);
            expected = archive_map;
        }
        if (!verify_archive_source(info, archive, source.local_disk, expected, snapshot)) {
            region_report("%s\n", "Archived firmware or map differs.\nNo changes made.");
            goto done;
        }
        source.archive = archive;
        source.table = expected;
        region_report("Verified %s.\n", archive->name);
    }


    for (uint32_t offset = NRIO_RAW_TABLE_BYTES; !bios && offset < UDISK_ALLOCATION_BYTES; offset += SECTOR) {
        if (!nrio_recovery_read((NRIO_RAW_SECONDARY_TABLE + offset) / SECTOR, 1, sector) ||
            (!blank(sector, SECTOR) && memcmp(sector, map + offset, SECTOR))) {
            region_report("%s\n", "Secondary map tail contains\nother data or is unreadable.");
            goto done;
        }
    }

    for (uint32_t i = 0; i < payload_sectors; ++i)
        patches[i] = (struct nrio_sector_patch){UDISK_PAYLOAD_NAND_OFFSET / SECTOR + i,
                                               payload + (i % block_sectors) * SECTOR, NULL};
    for (uint32_t i = 0; i < map_sectors; ++i)
        patches[payload_sectors + i] = (struct nrio_sector_patch){NRIO_RAW_SECONDARY_TABLE / SECTOR + i,
                                                                 map + i * SECTOR, NULL};

    ok = run_plan(root, info, snapshot, patches, payload_sectors + map_sectors,
             replace_xulu ? "Replace XuluMenu with stock" :
             bios ? "Install stock uDisk 1.45" : "Repair stock uDisk 1.45",
             false, payload, (replace_xulu || archive) ? &source : NULL, NULL, NULL, PLAN_WRITE, NULL);

done:
    free(patches);
    free(map);
    free(payload);
    free(source_table);
    free(archive_map);
    return ok;
}

/* Convert the direct-boot layout without importing another cart's tables.
   The live route identifies old firmware, but it need not still map all
   remnants of a previous ROM in the planned firmware write ranges. */
static bool convert_direct_boot(const char *root, const struct nrio_raw_info *info,
                              uint8_t *snapshot, bool preview)
{
    enum { SAFE_START = 0x20000, SAFE_BYTES = 0x20000,
           RUNTIME_END = UDISK_PAYLOAD_NAND_OFFSET + UDISK_BYTES,
           LEGACY_CHUNKS = (RUNTIME_END - NRIO_RAW_SECONDARY_TABLE) / MAP_BYTES };
    if (!root) {
        puts("Need DSi SD or Slot-2 storage\nfor the conversion backup.");
        return false;
    }
    uint32_t pages = nrio_recovery_pages_per_block();
    if ((pages != 64 && pages != 128) || info->sectors < RUNTIME_END / SECTOR) {
        puts("Unsupported NAND geometry.");
        return false;
    }
    const uint32_t block_sectors = pages * PAGE / SECTOR;
    struct nrio_boot_rom primary = nrio_inspect_primary_route(info->sectors);
    if (primary.address != NRIO_RAW_SECONDARY_TABLE || !recognized_map(primary) ||
        !primary.size || primary.size > (UDISK_MAP_BYTES / 4) * MAP_BYTES) {
        puts("Need a recognized direct boot\nROM at physical 0x40000.");
        return false;
    }

    uint8_t marker_sector[SECTOR];
    if (!nrio_recovery_read(NRIO_RAW_SECONDARY_TABLE / SECTOR - 1, 1, marker_sector) ||
        !memcmp(marker_sector + SECTOR - 4, "QAFE", 4)) {
        puts("Secondary boot is skipped or\nits marker is unreadable.");
        return false;
    }
    bool old_chunks[LEGACY_CHUNKS] = {false};
    for (uint32_t at = 0; at < primary.size; at += MAP_BYTES) {
        const uint32_t entry = at / MAP_BYTES;
        if (!(entry % (SECTOR / 4)) &&
            !nrio_recovery_read(NRIO_RAW_PRIMARY_TABLE / SECTOR + entry / (SECTOR / 4), 1, marker_sector)) {
            puts("Could not read direct-boot map.");
            return false;
        }
        const uint32_t address = word(marker_sector + (entry % (SECTOR / 4)) * 4);
        if (!full_map_entry(address, info->sectors) || address < NRIO_RAW_SECONDARY_TABLE) {
            puts("Direct-boot map is invalid or\noverlaps the safe-mode region.");
            return false;
        }
        if (address < RUNTIME_END) {
            unsigned index = (address - NRIO_RAW_SECONDARY_TABLE) / MAP_BYTES;
            if (old_chunks[index]) {
                puts("Direct-boot map repeats a chunk.");
                return false;
            }
            old_chunks[index] = true;
        }
    }

    size_t length = 0;
    bool bundled = false;
    if (!nrio_recovery_read_snapshot(0, snapshot, info->workspace_bytes)) {
        report_region_write_error();
        return false;
    }
    uint8_t *image = safe_image_source(root, SAFE_BYTES, &length, snapshot, &bundled, NULL, false);
    if (!image) return false;
    bool converted = false;
    uint8_t *safe = NULL, *primary_map = NULL, *secondary_map = NULL, *payload = NULL;
    struct nrio_sector_patch *patches = NULL;
    uint32_t *allocations = NULL;
    // Dumped compact ROMs can retain the old CRC after an ARM7 relocation.
    // Fix only the staged copy, then validate its layout and ARM7 boot stub.
    uint16_t crc = nrio_safe_mode_crc16(image, 0x15e);
    image[0x15e] = (uint8_t)crc;
    image[0x15f] = (uint8_t)(crc >> 8);
    if (!replacement_header(image, length)) {
        puts("Invalid safe-mode ROM layout.");
        goto done;
    }
    const uint32_t used = word(image + 0x80);
    const uint32_t src = word(image + 0x30), dest = word(image + 0x38), bytes = word(image + 0x3c);
    if (word(image + 0x34) != dest ||
        !((dest == 0x03800000 && bytes == 0x38) || (dest == 0x02380000 && bytes == SECTOR)) ||
        !safe_mode_payload_word(image + src, dest, bytes) ||
        (isDSiMode() && dest != 0x02380000)) {
        puts("Need compatible safe-mode ARM7.\nUse a DSi-patched ROM on DSi.");
        goto done;
    }

    // Never reclaim occupied space for safe mode. In the explicitly replaced
    // secondary-table and uDisk ranges, warn about unmapped main bytes but
    // do not infer ownership of spare data. The write preflight also checks
    // spare records for the pages the live map does name.
    // The stock map has eight 16 KiB entries per 128 KiB allocation.
    const uint32_t safe_allocated = UDISK_ALLOCATION_BYTES;
    unsigned leftover_pages = 0;
    uint32_t first_leftover = 0;
    const uint32_t block_bytes = pages * PAGE;
    for (uint32_t base = SAFE_START / block_bytes * block_bytes; base < RUNTIME_END; base += block_bytes) {
        if (base >= NRIO_RAW_SECONDARY_TABLE + UDISK_ALLOCATION_BYTES &&
            base < UDISK_PAYLOAD_NAND_OFFSET) continue;
        if (!nrio_recovery_read_snapshot(base / SECTOR, snapshot, info->workspace_bytes)) {
            report_region_write_error();
            goto done;
        }
        for (uint32_t row = 0; row < pages; ++row) {
            uint32_t physical = base + row * PAGE;
            bool in_safe = physical >= SAFE_START && physical < SAFE_START + safe_allocated;
            bool in_secondary = physical >= NRIO_RAW_SECONDARY_TABLE &&
                                physical < NRIO_RAW_SECONDARY_TABLE + UDISK_ALLOCATION_BYTES;
            bool in_runtime = physical >= UDISK_PAYLOAD_NAND_OFFSET;
            if (!in_safe && !in_secondary && !in_runtime) continue;
            bool owns = !in_safe && old_chunks[(physical - NRIO_RAW_SECONDARY_TABLE) / MAP_BYTES];
            const uint8_t *record = snapshot + row * (PAGE + SPARE);
            if (owns || blank(record, PAGE + SPARE)) continue;
            if (in_safe || !blank(record + PAGE, SPARE)) {
                region_report("Unexpected %s at %08lX.\nNo changes made.\n",
                              in_safe ? "safe-area data" : "spare data", (unsigned long)physical);
                goto done;
            }
            if (!leftover_pages++) first_leftover = physical;
        }
    }
    if (!nrio_recovery_read_snapshot(0, snapshot, info->workspace_bytes)) {
        report_region_write_error();
        goto done;
    }
    const uint32_t handoff = safe_mode_payload_word(image + src, dest, bytes);
    const uint8_t *first = snapshot + (PAGE + SPARE) + PAGE;
    const uint32_t signal = nrio_safe_mode_handoff(first);
    if (!signal || (handoff != NRIO_HANDOFF_DUAL && signal != handoff) ||
        (bundled && handoff != NRIO_HANDOFF_DUAL)) {
        region_report("No matching ARM7 handoff.\nNo changes made.\n");
        goto done;
    }
    for (unsigned page = 4; page <= 5; ++page) {
        if (memcmp(first, snapshot + page * (PAGE + SPARE) + PAGE, 0x38)) {
            puts("Safe-mode handoff differs from\nthis cart's boot spare.");
            goto done;
        }
    }

    const uint32_t safe_sectors = safe_allocated / SECTOR;
    const uint32_t primary_sectors = UDISK_MAP_BYTES / SECTOR;
    const uint32_t map_sectors = UDISK_ALLOCATION_BYTES / SECTOR;
    const uint32_t runtime_sectors = UDISK_BYTES / SECTOR;
    safe = malloc(safe_sectors * SECTOR);
    primary_map = malloc(UDISK_MAP_BYTES);
    secondary_map = malloc(UDISK_ALLOCATION_BYTES);
    payload = malloc(block_sectors * SECTOR);
    patches = malloc((safe_sectors + primary_sectors + map_sectors + runtime_sectors) * sizeof(*patches));
    allocations = malloc(UDISK_ALLOCATION_COUNT * sizeof(*allocations));
    if (!safe || !primary_map || !secondary_map || !payload || !patches || !allocations) {
        puts("Not enough RAM for conversion.");
        goto done;
    }
    memset(safe, 0xff, safe_sectors * SECTOR);
    memcpy(safe, image, used);
    memset(allocations, 0xff, UDISK_ALLOCATION_COUNT * sizeof(*allocations));
    allocations[0] = SAFE_START;
    udisk_expand_block_map(allocations, primary_map);
    for (unsigned i = 0; i < UDISK_ALLOCATION_COUNT; ++i)
        allocations[i] = i < UDISK_BYTES / UDISK_ALLOCATION_BYTES
            ? UDISK_PAYLOAD_NAND_OFFSET + i * UDISK_ALLOCATION_BYTES : UINT32_MAX;
    udisk_build_secondary_chunk(allocations, secondary_map);

    uint32_t count = 0;
    for (uint32_t i = 0; i < runtime_sectors; ++i)
        patches[count++] = (struct nrio_sector_patch){UDISK_PAYLOAD_NAND_OFFSET / SECTOR + i,
            payload + (i % block_sectors) * SECTOR, NULL};
    for (uint32_t i = 0; i < map_sectors; ++i)
        patches[count++] = (struct nrio_sector_patch){NRIO_RAW_SECONDARY_TABLE / SECTOR + i,
            secondary_map + i * SECTOR, NULL};

    // On 256 KiB erase blocks the safe image and primary table share block 0.
    // Keep their patches in LBA order so the block is erased only once.
    uint32_t last = count;
    for (uint32_t i = 0; i < safe_sectors; ++i)
        patches[count++] = (struct nrio_sector_patch){SAFE_START / SECTOR + i, safe + i * SECTOR, NULL};
    for (uint32_t i = 0; i < primary_sectors; ++i)
        patches[count++] = (struct nrio_sector_patch){NRIO_RAW_PRIMARY_TABLE / SECTOR + i,
            primary_map + i * SECTOR, NULL};
    if (pages == 128) qsort(patches + last, count - last, sizeof(*patches), compare_patch);

    char warning[192];
    if (leftover_pages) {
        snprintf(warning, sizeof(warning), "Old direct boot is overwritten.\n"
                 "%u unmapped page(s) replaced.\nFirst at 0x%06lX.\n"
                 "Install safe mode + uDisk 1.45.\nNo filesystem format.",
                 leftover_pages, (unsigned long)first_leftover);
    } else {
        strcpy(warning, "Old direct boot is overwritten.\n"
               "Install safe mode + uDisk 1.45.\nNo filesystem format.");
    }
    strncat(warning, bundled ? "\nSource: universal safe mode" : "\nSource: safe-replacement.nds",
            sizeof(warning) - strlen(warning) - 1);
    converted = run_plan(root, info, snapshot, patches, count, "Convert direct-boot cart", false,
             payload, NULL, NULL, warning, preview ? PLAN_PREVIEW : PLAN_CONVERSION, NULL);
done:
    free(allocations);
    free(patches);
    free(payload);
    free(secondary_map);
    free(primary_map);
    free(safe);
    free(image);
    return converted;
}

bool nrio_convert_direct_boot(const char *root, const struct nrio_raw_info *info,
                              uint8_t *snapshot, bool preview)
{
    if (!preview || !root) return convert_direct_boot(root, info, snapshot, preview);
    char path[64];
    snprintf(path, sizeof(path), "%s/CONVERSION-PREVIEW.TXT", root);
    region_log = fopen(path, "w");
    if (region_log)
        fprintf(region_log, "Direct-boot conversion preview. NAND ID %08lX.\n",
                (unsigned long)info->nand_id);
    const bool ok = convert_direct_boot(root, info, snapshot, true);
    if (region_log) {
        bool saved = fprintf(region_log, "%s. No NAND writes made.\n",
                             ok ? "Preflight passed" : "Preflight stopped") >= 0 && !ferror(region_log);
        if (fclose(region_log)) saved = false;
        region_log = NULL;
        if (saved) puts("Saved CONVERSION-PREVIEW.TXT.");
    }
    return ok;
}

// Older XuluMenu installers wrote just enough 128 KiB allocations for
// the compact image. Identify the family inside ARM9, independently of
// cart ID and build CRC. Never treat an arbitrary compact SRL as a menu.
static bool legacy_file_menu(struct nrio_boot_rom rom, uint32_t mapped)
{
    static const char marker[] = "==>> XuluMenu <<==";
    uint8_t data[SECTOR];
    if ((rom.kind != NRIO_BOOT_COMPACT && rom.kind != NRIO_BOOT_XULU) ||
        rom.address != UDISK_PAYLOAD_NAND_OFFSET ||
        rom.size < SECTOR || rom.size > mapped || rom.size > MAX_CUSTOM_BYTES ||
        !nrio_recovery_read(rom.address / SECTOR, 1, data) ||
        word(data + 0x80) != rom.size || !replacement_header(data, rom.size)) return false;
    const uint32_t start = word(data + 0x20), end = start + word(data + 0x2c);
    unsigned matched = 0;
    for (uint32_t at = start; at < end; ++at) {
        if ((at == start || !(at % SECTOR)) &&
            !nrio_recovery_read((rom.address + at) / SECTOR, 1, data)) return false;
        uint8_t c = data[at % SECTOR];
        if (c == marker[matched]) {
            if (++matched == sizeof marker - 1) return true;
        } else {
            matched = c == marker[0];
        }
    }
    return false;
}

/* A raw compact SRL, not a normal .nds or an updater with sector tags. */
static bool install_custom(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot,
                           bool managed, bool preview, bool missing_map, struct nrio_disk_review *manual)
{
    bool ok = false;
    const char *title = managed ? "Install " NRIO_XULUDISK_LABEL : "Install custom uDisk";
    if (!root) {
        puts("Need independent storage\nfor the ROM and backup.");
        return false;
    }
    uint32_t pages = nrio_recovery_pages_per_block();
    if ((pages != 64 && pages != 128) || info->sectors < 0x180000 / SECTOR) return false;
    uint32_t block_sectors = pages * PAGE / SECTOR;
    struct nrio_boot_rom primary = nrio_inspect_primary_route(info->sectors);
    const bool compact_primary = managed && compact_boot_area(primary);
    bool sunny = false;
    struct nrio_boot_rom secondary = nrio_inspect_boot(NRIO_RAW_SECONDARY_TABLE, info->sectors);
    // Unknown hardware can still supply an inventory. Do not pass an
    // unidentified primary route to the installer or infer geometry here.
    if (managed && !compact_primary && primary.kind != NRIO_BOOT_STOCK &&
        primary.kind != NRIO_BOOT_PATCHED && primary.kind != NRIO_BOOT_READ_ERROR &&
        secondary.kind != NRIO_BOOT_READ_ERROR) {
        uint32_t map, image;
        char body[160];
        if (disk_map(info, &map) && disk_source(info, false, &image))
            snprintf(body, sizeof body, "Primary: %s\nMap CRC %08lX\nuDisk CRC %08lX\n"
                     "Boot route unverified.\nNo NAND writes.", nrio_boot_kind_name(primary.kind),
                     (unsigned long)map, (unsigned long)image);
        else
            snprintf(body, sizeof body, "Primary: %s\nNo verified secondary map.\n"
                     "Use Check Cart. No writes.", nrio_boot_kind_name(primary.kind));
        nrio_disk_panel("Read-only identification", body, true);
        puts(body);
        return false;
    }
    if (!recognized_map(primary) || secondary.kind == NRIO_BOOT_READ_ERROR ||
        secondary.kind == NRIO_BOOT_SKIPPED) {
        puts("Boot route could not be verified.\nNo changes made.");
        return false;
    }

    const bool safe = primary.kind == NRIO_BOOT_STOCK || primary.kind == NRIO_BOOT_PATCHED;
    const bool seed_secondary = safe && secondary.kind == NRIO_BOOT_ERASED;
    bool direct = (!safe && secondary.kind == NRIO_BOOT_ERASED) ||
                  (secondary.kind == NRIO_BOOT_UNKNOWN && primary.address == NRIO_RAW_SECONDARY_TABLE);
    bool linker = managed && primary.kind==NRIO_BOOT_PATCHED &&
                  linker_route(info,primary,secondary);
    if (manual) {
        // The DSGB header and disjoint primary map identify the roles of
        // the blocks. Do not classify a direct boot ROM as a firmware slot.
        uint8_t header[SECTOR];
        if ((!safe && !compact_primary) || direct || seed_secondary ||
            secondary.kind==NRIO_BOOT_DIRECT_DS || secondary.address!=UDISK_PAYLOAD_NAND_OFFSET ||
            !nrio_recovery_read(2,1,header) || memcmp(header,"DSGB",4) || memcmp(header+12,"DSGB",4)) {
            nrio_disk_panel("Check boot layout","Cannot locate a separate\nfirmware area. Use Recovery\nto review the boot region.\nNo writes.",true);
            return false;
        }
        linker=false;
    }
    // After the first flash the DS-Linker wrapper is gone, but the old FAT
    // remains until migration. Verify the installed image below before writing.
    const bool linker_update = managed && missing_map && !manual &&
        primary.kind == NRIO_BOOT_PATCHED && secondary.kind == NRIO_BOOT_COMPACT &&
        linker_boot(info, primary, secondary);
    if (missing_map && !linker && !linker_update && !manual) {
        nrio_disk_panel("Save check stopped", NRIO_DISK_NO_MAP, true);
        return false;
    }
    if ((!direct && !seed_secondary && !linker && !manual && !recognized_map(secondary)) || (direct && safe)) {
        if (managed)
            nrio_disk_panel("Unknown firmware","Use Manual XuluDisk review\nin XuluDisk Manager.\nNo changes made.",true);
        puts("No usable custom uDisk route.\nActive safe mode is kept.");
        return false;
    }
    uint32_t map_address = direct ? NRIO_RAW_PRIMARY_TABLE : NRIO_RAW_SECONDARY_TABLE;
    struct nrio_boot_rom current = direct ? primary : secondary;
    struct verified_source route = {.primary = primary, .compact_primary = compact_primary};
    uint32_t live_crc = 0;
    if (managed) {
        if ((!compact_primary && !safe) ||
            direct || seed_secondary || current.address != UDISK_PAYLOAD_NAND_OFFSET ||
            !primary.size || primary.size > SAFE_LIMIT) {
            nrio_disk_panel("Unsupported cart layout", "Cannot locate separate uDisk\nand recovery areas.\nRun Check Cart. Do not format.\nNo firmware changes.", true);
            puts("Unsupported boot route.\nKeep current firmware.");
            return false;
        }
        for (uint32_t off=0; off<primary.size; off+=MAP_BYTES) {
            uint32_t addr;
            if (!read_mapping(NRIO_RAW_PRIMARY_TABLE,off,&addr) ||
                !full_map_entry(addr,info->sectors) || addr>=NRIO_RAW_SECONDARY_TABLE) {
                nrio_disk_panel("Recovery area unclear", "Cannot verify the recovery area.\nRun Check Cart. Do not format.\nNo firmware changes.", true);
                puts("Unsafe primary map.");
                return false;
            }
            if (addr < 0x18000 || (compact_primary && addr < 0x20000)) {
                nrio_disk_panel("Recovery area unclear", "Boot data overlaps the map.\nRun Check Cart. No writes.", true);
                return false;
            }
            for (unsigned j=0; j<off/MAP_BYTES; ++j)
                if (route.primary_map[j] == addr) {
                    nrio_disk_panel("Duplicate boot entry", "Two sections share space.\nRun Check Cart. No writes.", true);
                    return false;
                }
            route.primary_map[off/MAP_BYTES]=addr;
        }
        puts("Checking uDisk map...");
        uint32_t extent = UDISK_BYTES;
        if (!inspect_disk_map(info, &route.map_crc, safe && !manual ? &extent : NULL, manual!=NULL)) {
            nrio_disk_panel("Map check stopped", "Cannot verify where uDisk fits.\nRun Check Cart before retrying.\nNo firmware changes.", true);
            puts("Map or read mismatch.");
            return false;
        }
        if (extent < UDISK_BYTES) route.short_bytes = extent;
        bool marked;
        if (!inspect_disk_source(info,compact_primary,&live_crc,&marked)) {
            nrio_disk_panel("Cannot read uDisk", "Cart reads failed or differed.\nPower off, reseat the cart,\nthen run Check Cart.\nNo firmware changes.", true);
            puts("Firmware read mismatch.");
            return false;
        }
        if (manual) {
            if (!boot_snapshot(info,snapshot,&route.boot_crc)) {
                nrio_disk_panel("Boot read failed","Check the cart connection.\nNo writes.",true);
                return false;
            }
            route.manual=true;
            route.legacy_fat=missing_map;
            current.size=UDISK_BYTES;
        }
        if (linker || linker_update) {
            const bool verified = linker ? live_crc == LINKER_PREFIX :
                                  marked || xuludisk_release(live_crc);
            if (route.map_crc != LINKER_MAP || !verified ||
                !linker_primary(info,&primary) ||
                !boot_snapshot(info, snapshot, &route.boot_crc)) {
                nrio_disk_panel("Check DS-Linker", "Map or firmware mismatch.\nNo changes made.", true);
                return false;
            }
            route.linker = linker;
            route.legacy_fat = missing_map;
            // Limit the plan to the verified prefix, never the wrapper size.
            current.size = UDISK_BYTES;
        }
        if (compact_primary && live_crc == SUNNY_MIXED_CRC) {
            // Only the interrupted image needs the exact captured layout.
            if (secondary.kind != NRIO_BOOT_COMPACT || route.map_crc != EXTENDED_DISK_MAP ||
                primary.address != 0x20000 || primary.arm7_address != 0x34800 ||
                primary.size != 0x17640 || !sunny_boot(info, snapshot)) {
                if (!sunny_review(info, primary))
                    nrio_disk_panel("Incomplete firmware", "No matching recovery layout.\nKeep backups. No writes.", true);
                return false;
            }
            route.sunny = sunny = true;
            puts("Interrupted uDisk recognized.");
        } else if (compact_primary && !pin_compact_primary(&route, info, snapshot)) {
            nrio_disk_panel("Cannot verify boot ROM", "Check the cart connection.\nRun Check Cart. No writes.", true);
            return false;
        }
        const bool legacy = safe && !manual && !linker && !marked && !xuludisk_release(live_crc) &&
            legacy_file_menu(current, extent);
        if (legacy && !route.short_bytes) route.legacy_extent=extent;
        if (route.short_bytes && (!legacy || !boot_snapshot(info, snapshot, &route.boot_crc))) {
            nrio_disk_panel("Check short uDisk map", "Cannot verify the old menu.\nKeep the cart unchanged.", true);
            return false;
        }
        if (route.short_bytes)
            printf("XuluMenu: %lu to 6 allocations.\n", (unsigned long)(route.short_bytes / UDISK_ALLOCATION_BYTES));
        const char *source = manual ? "Manual firmware review" : linker ? "DS-Linker 1.23O" : legacy ? "Legacy XuluMenu" :
            sunny ? "Sunny Flash interrupted" :
            live_crc == stock_payload.image_crc ? "Stock uDisk 1.45" :
            live_crc == fire16_payload.image_crc && current.kind == NRIO_BOOT_UDISK ? "Stock 1.45, Fire16 padding" :
            live_crc == 0xb7ccd565 ? "Autoboot Compact" : marked ? "XuluDisk local build" : xuludisk_release(live_crc);
        printf("Cart %08lX\n%s\n", (unsigned long)live_crc, source ? source : "Unknown. No changes.");
        if (!source) {
            char reason[192];
            snprintf(reason, sizeof reason, "Unrecognized uDisk version.\nNo firmware changes.\nUse Manual XuluDisk review\nin XuluDisk Manager.\n"
                     "Map CRC %08lX\nuDisk CRC %08lX",
                     (unsigned long)route.map_crc, (unsigned long)live_crc);
            nrio_disk_panel("Read-only identification", reason, true);
            return false;
        }
        if (manual) {
            if (preview) {
                *manual=(struct nrio_disk_review){
                    .id=info->nand_id, .sectors=info->sectors, .pages=pages, .boot=route.boot_crc,
                    .map=route.map_crc, .image=live_crc, .missing=missing_map
                };
            } else if (!manual->valid || manual->id!=info->nand_id || manual->sectors!=info->sectors ||
                       manual->pages!=pages || manual->missing!=missing_map || manual->boot!=route.boot_crc ||
                       manual->map!=route.map_crc || manual->image!=live_crc) {
                nrio_disk_panel("Review expired","Cart or firmware changed.\nStart a new review. No writes.",true);
                return false;
            }
        }
        if (isDSiMode() && primary.kind == NRIO_BOOT_STOCK) {
            nrio_disk_panel("Stock safe mode", "On DSi, patch safe mode first.\nUtility Menu > Recovery >\nAdvanced NAND tools >\nPatch safe mode for DSi.\nNo changes made.", true);
            puts("DSi needs patched safe mode.");
            return false;
        }
    }
    bool replace_runtime = current.address == UDISK_PAYLOAD_NAND_OFFSET;
    /* Do not confuse a random compact ROM in the secondary slot with a
       writable standard runtime allocation. No relocation is attempted. */
    if (!direct && !seed_secondary && !replace_runtime) {
        puts("Secondary ROM is not in the\nstandard uDisk area.");
        return false;
    }
    uint32_t old_chunks = 0;
    if (replace_runtime) {
        if (!current.size || current.size > MAX_CUSTOM_BYTES) return false;
        old_chunks = (current.size + MAP_BYTES - 1) / MAP_BYTES;
        for (uint32_t i = 0; i < old_chunks; ++i) {
            uint32_t address;
            if (!read_mapping(map_address, i * MAP_BYTES, &address) ||
                address != UDISK_PAYLOAD_NAND_OFFSET + i * MAP_BYTES) {
                puts("Current uDisk map is fragmented.");
                return false;
            }
        }
        // Compact installers map in 128 KiB units, even when the SRL
        // header's used size ends much earlier. An exact contiguous entry
        // proves ownership of that padding. A terminator or other value
        // ends the known allocation.
        const uint32_t per_allocation = UDISK_ALLOCATION_BYTES / MAP_BYTES;
        const uint32_t rounded = (old_chunks + per_allocation - 1) /
                                 per_allocation * per_allocation;
        while (old_chunks < rounded) {
            uint32_t address;
            if (!read_mapping(map_address, old_chunks * MAP_BYTES, &address)) return false;
            if (address != UDISK_PAYLOAD_NAND_OFFSET + old_chunks * MAP_BYTES) break;
            ++old_chunks;
        }
    } else if (!seed_secondary && !map_disjoint(map_address, current, info->sectors,
                              UDISK_PAYLOAD_NAND_OFFSET, UDISK_PAYLOAD_NAND_OFFSET + MAX_CUSTOM_BYTES)) {
        puts("Current ROM overlaps uDisk area.");
        return false;
    }

    struct hidden_payload input = {0}, previous = {0};
    uint8_t *buffer = malloc(block_sectors * SECTOR), *map = malloc(UDISK_ALLOCATION_BYTES);
    uint8_t *before = malloc(UDISK_ALLOCATION_BYTES);
    struct nrio_sector_patch *patches = NULL;
    char path[64];
    snprintf(path, sizeof(path), managed ? "%s/XuluDisk.nds" : "%s/udisk-replacement.nds", root);
    if (managed) {
        input.file = fopen(DISK_EMBEDDED, "rb");
        input.embedded = input.file != NULL;
    }
    if (!input.file) input.file = fopen(path, "rb");
    if (!buffer || !map || !before || !input.file || fseek(input.file, 0, SEEK_END)) {
        if (managed) nrio_disk_panel("Setup stopped", !input.file ?
            "Missing firmware file.\n#Copy the package to SD\nnrioFiles/XuluDisk.nds\nThen run Review again." :
            "Memory or file read failed.\nRestart and run Review again.", true);
        puts(managed ? "Need nrioFiles/XuluDisk.nds\nand free RAM." : "Need udisk-replacement.nds\nin nrioFiles and free RAM.");
        goto done;
    }
    long length = ftell(input.file);
    if (length < SECTOR || length > (managed ? UDISK_BYTES : MAX_CUSTOM_BYTES)) {
        if (managed) nrio_disk_panel("Wrong firmware size", "Need compact XuluDisk.nds\nup to 768 KiB. No writes.", true);
        puts("Custom ROM size is invalid.");
        goto done;
    }
    input.raw_bytes = (uint32_t)length;
    if (!read_custom_chunk(&input, 0, buffer)) goto done;
    uint32_t used = word(buffer + 0x80);
    if (used != input.raw_bytes || !replacement_header(buffer, used)) {
        if (managed) nrio_disk_panel("Check firmware file", "Need " NRIO_XULUDISK_LABEL
            "\nUse matching files from the\nsame package. No writes.", true);
        puts("Need a compact ROM whose file\nsize matches its header.");
        goto done;
    }

    const bool stamped = managed && disk_marker(buffer);
    const uint32_t expected_stamp = word(buffer + 0x17c);
    uint32_t stamp = 0;
    uint32_t chunks = managed ? UDISK_BYTES / UDISK_ALLOCATION_BYTES : (input.raw_bytes + UDISK_ALLOCATION_BYTES - 1) / UDISK_ALLOCATION_BYTES;
    uint32_t blocks = (chunks * UDISK_ALLOCATION_BYTES + block_sectors * SECTOR - 1) /
                      (block_sectors * SECTOR);
    uint32_t payload_sectors = chunks * UDISK_ALLOCATION_BYTES / SECTOR;
    // Up to 1 MiB of payload needs 64 entries plus the terminator. Keep
    // the rest of an existing secondary table, including its footer.
    _Static_assert((MAX_CUSTOM_BYTES / MAP_BYTES + 1) * sizeof(uint32_t) <= SECTOR,
                   "Custom uDisk entries and terminator must fit the first sector");
    const uint32_t map_sectors = direct && !replace_runtime ? NRIO_RAW_TABLE_BYTES / SECTOR
                               : seed_secondary ? UDISK_ALLOCATION_BYTES / SECTOR : 1;
    uint32_t end = UDISK_PAYLOAD_NAND_OFFSET + payload_sectors * SECTOR;
    if (!direct && !map_disjoint(NRIO_RAW_PRIMARY_TABLE, primary, info->sectors,
                                  UDISK_PAYLOAD_NAND_OFFSET, end)) {
        /* If both routes point to the same contiguous runtime, keep the
           existing primary map. Don't extend beyond what it already maps. */
        if (primary.address != current.address || primary.size != current.size || used > current.size) {
            puts("Primary route overlaps uDisk.");
            goto done;
        }
        for (uint32_t i = 0; i < old_chunks; ++i) {
            uint32_t address;
            if (!read_mapping(NRIO_RAW_PRIMARY_TABLE, i * MAP_BYTES, &address) ||
                address != UDISK_PAYLOAD_NAND_OFFSET + i * MAP_BYTES) goto done;
        }
    }

    if (route.short_bytes) old_chunks = route.short_bytes / MAP_BYTES;
    input.mapped_bytes = old_chunks * MAP_BYTES;
    // The live contiguous firmware may be reached through either table.
    // If the primary boots the runtime directly, require an erased secondary.
    input.match_old_tail = replace_runtime &&
        (direct ? secondary.kind == NRIO_BOOT_ERASED : safe);
    if (input.match_old_tail && input.mapped_bytes < payload_sectors * SECTOR) {
        snprintf(path, sizeof(path), "%s/udisk-previous.nds", root);
        previous.file = fopen(path, "rb");
        if (previous.file && !fseek(previous.file, 0, SEEK_END)) {
            const long previous_size = ftell(previous.file);
            if (previous_size >= SECTOR && previous_size <= MAX_CUSTOM_BYTES) {
                previous.raw_bytes = (uint32_t)previous_size;
                if (read_custom_chunk(&previous, 0, buffer) &&
                    word(buffer + 0x80) == previous.raw_bytes &&
                    replacement_header(buffer, previous.raw_bytes))
                    input.previous = &previous;
            }
        }
    }
    uint32_t target_crc = UINT32_MAX;
    for (uint32_t i = 0; i < chunks; ++i) {
        if (!read_custom_chunk(&input, i, buffer)) goto done;
        if (managed && !i && (word(buffer + 0x80) != used || !replacement_header(buffer, used) ||
            disk_marker(buffer) != stamped || word(buffer + 0x17c) != expected_stamp)) {
            nrio_disk_panel("Firmware changed", "Review the file again.", true);
            goto done;
        }
        if (stamped) stamp = i ? nrio_update_crc32(stamp, buffer, UDISK_ALLOCATION_BYTES)
                               : marker_crc_start(buffer, UDISK_ALLOCATION_BYTES);
        if (managed) target_crc = nrio_update_crc32(target_crc, buffer, UDISK_ALLOCATION_BYTES);
        input.chunks[i] = nrio_update_crc32(UINT32_MAX, buffer, UDISK_ALLOCATION_BYTES) ^ UINT32_MAX;
    }
    if (managed) {
        input.target_crc = target_crc ^ UINT32_MAX;
        if (!(stamped && (stamp ^ UINT32_MAX) == expected_stamp) &&
            !(used == NRIO_XULUDISK_BYTES && input.target_crc == NRIO_XULUDISK_CRC)) {
            nrio_disk_panel("Firmware mismatch", "Check file or rebuild with\nthe latest XuluMenu Makefile.\nNo writes.", true);
            puts("Wrong XuluDisk build.");
            goto done;
        }
        if (manual && preview) manual->target = input.target_crc;
        if (manual && !preview && manual->target != input.target_crc) {
            nrio_disk_panel("Review expired", "Target changed. Review again.", true);
            goto done;
        }
        if (live_crc == input.target_crc) {
            nrio_disk_panel("XuluDisk Manager", route.map_crc==LINKER_MAP ?
                            NRIO_DISK_INSTALLED :
                            NRIO_XULUDISK_LABEL "\nAlready installed and verified.\nNo changes made.", true);
            puts("Already installed. Verified.\nNo writes needed.");
            goto done;
        }
        input.disk_route = &route;
        input.disk_crc = live_crc;
        puts(input.embedded ? "Using built-in firmware." : "Using external firmware.");
        printf("Target XuluDisk %08lX\n", (unsigned long)input.target_crc);
    }
    if (managed && !route.short_bytes && (manual || compact_primary || route.map_crc != STANDARD_DISK_MAP || live_crc == fire16_payload.image_crc)) {
        // The existing table already covers the entire target.
        // Never shorten it. Program the header block last.
        if (payload_sectors != blocks * block_sectors || chunks != 6) goto done;
        patches = malloc(payload_sectors * sizeof(*patches));
        if (!patches) goto done;
        for (uint32_t i = 0; i < payload_sectors; ++i) {
            uint32_t pos = (i + block_sectors) % payload_sectors;
            patches[i] = (struct nrio_sector_patch){UDISK_PAYLOAD_NAND_OFFSET / SECTOR + pos,
                buffer + (pos % block_sectors) * SECTOR, NULL};
        }
        input.payload_sectors = payload_sectors;
        input.mapped_bytes = UDISK_BYTES;
        input.table_label = "Secondary table";
        ok = run_plan(root, info, snapshot, patches, payload_sectors,
                 sunny ? "Sunny Flash recovery" : title,
                 false, buffer, NULL, &input,
                 missing_map ? "Save journal unavailable.\nBack up files and SRAM first.\nLegacy FAT needs a format\nafter XuluDisk installation." :
                 sunny ? "Interrupted uDisk. Replace only\nthree firmware blocks. Keep\nboth boot maps intact."
                       : "Preserve both boot maps.\nWrite verified firmware only.",
                 preview ? PLAN_PREVIEW : PLAN_WRITE, NULL);
        goto done;
    }
    /* A 128-page erase block can include one trailing padding allocation. */
    if (payload_sectors < blocks * block_sectors) {
        memset(buffer, 0xff, UDISK_ALLOCATION_BYTES);
        input.chunks[chunks] = nrio_update_crc32(UINT32_MAX, buffer, UDISK_ALLOCATION_BYTES) ^ UINT32_MAX;
    }

    if (direct && secondary.kind == NRIO_BOOT_ERASED &&
        (!nrio_recovery_read(NRIO_RAW_SECONDARY_TABLE / SECTOR, NRIO_RAW_TABLE_BYTES / SECTOR, before) ||
         !blank(before, NRIO_RAW_TABLE_BYTES))) {
        puts("Secondary table is not empty.\nNo changes made.");
        goto done;
    }
    if (!nrio_recovery_read(map_address / SECTOR, map_sectors, before)) goto done;
    uint32_t allocations[UDISK_ALLOCATION_COUNT];
    for (uint32_t i = 0; i < UDISK_ALLOCATION_COUNT; ++i)
        allocations[i] = i < chunks ? UDISK_PAYLOAD_NAND_OFFSET + i * UDISK_ALLOCATION_BYTES : UINT32_MAX;
    udisk_build_secondary_chunk(allocations, map);
    if (seed_secondary && !blank(before, UDISK_ALLOCATION_BYTES)) {
        puts("Secondary table area not blank.");
        goto done;
    }
    if (!seed_secondary && (!direct || replace_runtime)) {
        // Replace the active entries and the first unused entry. The block
        // rewrite preserves all other main/spare records from the snapshot.
        const uint32_t per_allocation = UDISK_ALLOCATION_BYTES / MAP_BYTES;
        const uint32_t new_entries = chunks * per_allocation;
        const uint32_t entries = old_chunks > new_entries ? old_chunks : new_entries;
        size_t changed_bytes = (entries + 1) * sizeof(uint32_t);
        memcpy(map + changed_bytes, before + changed_bytes, SECTOR - changed_bytes);
    }
    if (route.short_bytes) {
        // Only the first sector is changed. Bind final readback to the
        // complete predicted map including its existing footer and padding.
        if (!nrio_recovery_read(map_address / SECTOR + 1, UDISK_ALLOCATION_BYTES / SECTOR - 1,
                                before + SECTOR) ||
            (nrio_update_crc32(UINT32_MAX, before, UDISK_ALLOCATION_BYTES) ^ UINT32_MAX) != route.map_crc) {
            puts("Boot map changed or unreadable.\nNo changes made.");
            goto done;
        }
        uint32_t crc = nrio_update_crc32(UINT32_MAX, map, SECTOR);
        route.expanded_crc = nrio_update_crc32(crc, before + SECTOR,
                                               UDISK_ALLOCATION_BYTES - SECTOR) ^ UINT32_MAX;
    }
    patches = malloc((payload_sectors + map_sectors) * sizeof(*patches));
    if (!patches) goto done;
    // Stage complete new erase blocks first. If staging stops early, the
    // current compact image and its table still point to the original ROM.
    const uint32_t mapped_sectors = input.mapped_bytes / SECTOR;
    const uint32_t first_new_block = (mapped_sectors + block_sectors - 1) /
                                     block_sectors * block_sectors;
    uint32_t first = payload_sectors;
    if (input.match_old_tail && first_new_block < payload_sectors)
        first = first_new_block;
    uint32_t planned = 0;
    for (uint32_t i = first; i < payload_sectors; ++i)
        patches[planned++] = (struct nrio_sector_patch){UDISK_PAYLOAD_NAND_OFFSET / SECTOR + i,
            buffer + i % block_sectors * SECTOR, NULL};
    // When expanding a short menu, stage the new space first and leave
    // the live header until the rest of the payload has verified.
    for (uint32_t i = 0; i < first; ++i) {
        uint32_t pos = route.short_bytes ? (i + block_sectors) % first : i;
        patches[planned++] = (struct nrio_sector_patch){UDISK_PAYLOAD_NAND_OFFSET / SECTOR + pos,
            buffer + pos % block_sectors * SECTOR, NULL};
    }
    for (uint32_t i = 0; i < map_sectors; ++i)
        patches[payload_sectors + i] = (struct nrio_sector_patch){map_address / SECTOR + i,
            map + i * SECTOR, before + i * SECTOR};
    input.payload_sectors = payload_sectors;
    input.table_label = direct ? "Primary table" : "Secondary table";
    const char *warning = direct
        ? "Write uDisk payload first.\nUpdate primary table at 0x8000."
        : seed_secondary
            ? "Write uDisk payload first.\nCreate second table at 0x40000."
            : "Write uDisk payload first.\nUpdate second table at 0x40000.\nOther map bytes are kept.";
    if (route.short_bytes) warning = "Replace hidden XuluMenu.\nExpand map. Keep safe mode.\nDo not interrupt power.";
    else if (managed) warning = "Replace hidden uDisk only.\nKeep safe mode and files.\nDo not interrupt power.";
    ok = run_plan(root, info, snapshot, patches, payload_sectors + map_sectors, title,
                       false, buffer, NULL, &input, warning, preview ? PLAN_PREVIEW : PLAN_WRITE, NULL);
    if (ok && managed && !preview) puts(NRIO_XULUDISK_LABEL " verified.");
done:
    if (previous.file) fclose(previous.file);
    if (input.file) fclose(input.file);
    free(patches);
    free(before);
    free(map);
    free(buffer);
    return ok;
}

void nrio_install_custom_udisk(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot)
{
    install_custom(root,info,snapshot,false,false,false,NULL);
}

bool nrio_manage_xuludisk(const char *root, const struct nrio_raw_info *info,
                          uint8_t *snapshot, bool preview)
{
    return install_custom(root,info,snapshot,true,preview,false,NULL);
}

bool nrio_install_unmapped_linker(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot)
{
    return install_custom(root,info,snapshot,true,false,true,NULL);
}

bool nrio_reviewed_xuludisk(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot,
                             struct nrio_disk_review *review, bool preview, bool missing)
{
    if (!review || !root || !snapshot || !info) return false;
    if (preview) review->valid=false;
    else if (!review->valid) return false;
    const bool ok=install_custom(root,info,snapshot,true,preview,missing,review);
    review->valid=preview && ok;
    return ok;
}

bool nrio_install_region(const char *root, const struct nrio_raw_info *info,
                         void *snapshot, bool udisk, bool bios)
{
    if (root) {
        mkdir(root, 0777);
        char path[56];
        snprintf(path, sizeof(path), "%s/ADVANCED.TXT", root);
        region_log = fopen(path, "a");
        if (!region_log) puts("Could not open ADVANCED.TXT.");
        if (region_log) fprintf(region_log, "\n%s, NAND %08lX\n",
                                bios ? "uDisk BIOS update" : udisk ? "uDisk repair" : "Safe-mode replacement",
                                (unsigned long)info->nand_id);
    }
    bool ok=false;
    if (udisk) ok=install_stock_udisk(root, info, snapshot, bios);
    else install_safe_replacement(root, info, snapshot);
    if (region_log) {
        struct nrio_raw_write_error error;
        nrio_recovery_get_write_error(&error);
        if (error.stage) fprintf(region_log, "Write stage %lu, page 0x%lX, detail 0x%lX.\n",
                                 (unsigned long)error.stage, (unsigned long)error.page,
                                 (unsigned long)error.detail);
        if (fclose(region_log)) puts("Could not save ADVANCED.TXT.");
        region_log = NULL;
    }
    return ok;
}
