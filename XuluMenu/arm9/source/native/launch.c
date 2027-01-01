#include "launch.h"
#include "../../../common/retail-nand.h"
#include "banked.h"
#include "b7-repair.h"
#include "b7-cache.h"
#include "b7-auto.h"
#include <fat.h>
#include <unistd.h>
#include <errno.h>
#include "../../nrio-driver/nand/checked_read.h"
#include "rom-map.h"
#include "retail-map.h"
#include "retail-slot.h"
#include "save-transport.h"
#include "save-stripe.h"
#include "save-files.h"
#include "../nds_loader_arm9.h"
#include "save-type.h"
#include "../../../common/native-retail-profile.h"

#include <nds.h>
#include <nds/arm9/dldi.h>
#include <stdio.h>
#include "compact-stdio.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../../nrio-driver/dldi/iointerface.h"
#include "../../nrio-driver/ftl/mapping.h"
#include "../../nrio-driver/ftl/state.h"
#include "../../nrio-driver/card/bus.h"
#include "../../nrio-driver/nand/page.h"

// Keep DS filesystem access and raw map translation on the same NRIO
// state. The embedded DLDI remains available to child homebrew. Leave
// foreign DLDI devices and the separate recovery bridge on their own mounts.
static bool linked_ds;
#ifdef XULU_MENU
bool xulu_mount_ds_cart(void)
{
    static const DISC_INTERFACE cart = {
        .ioType = 'N' | ('R' << 8) | ('I' << 16) | ('O' << 24),
        .features = FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_SLOT_NDS,
        .startup = DLDI_Startup, .isInserted = DLDI_IsInserted,
        .readSectors = DLDI_ReadSectors, .writeSectors = DLDI_WriteSectors,
        .clearStatus = DLDI_ClearStatus, .shutdown = DLDI_Shutdown,
    };
    const DISC_INTERFACE *driver = dldiGetInternal();
    linked_ds=false;
    if (!driver || driver->ioType!=cart.ioType) return fatInitDefault();
    sysSetCardOwner(BUS_OWNER_ARM9);
    linked_ds=fatMountSimple("fat",&cart) && chdir("fat:/")==0;
    return linked_ds;
}
#endif

static bool read_sector(void *context, uint32_t lba, uint8_t out[512])
{
    const DISC_INTERFACE *disk = context;
    return disk->readSectors(lba, 1, out);
}

static bool read_linked_nrio(void *unused, uint32_t lba, uint8_t out[512])
{
    (void)unused;
    return DLDI_ReadSectors(lba, 1, out);
}

static bool physical_sector(void *ignored, uint32_t lba, uint32_t *address)
{
    (void)ignored;
    return nrio_lookup_mapped_sector(lba, address);
}

static bool read_slot_page(void *context, uint32_t address, uint32_t *data, uint32_t *spare)
{
    (void)context;
    nrio_set_nand_address(address);
    nrio_read_nand_spare(spare);
    for (unsigned i = 0; i < 4 && !nrio_bus_fault; ++i)
        nrio_read_nand_sector(data + i * 128, i);
    if (!nrio_bus_fault) XULU_PROGRESS();
    return !nrio_bus_fault;
}

static bool equal_pending_pages(void *context, uint32_t source, uint32_t candidate, uint32_t bytes)
{
    static uint32_t data[2][XULU_MAP_PAGE_BYTES / 4];
    uint32_t spare[2][XULU_MAP_PAGE_SPARE / 4];
    const uint32_t block_size = nrio_pages_per_block * XULU_MAP_PAGE_BYTES;
    if (nrio_bus_fault || (block_size != 0x20000 && block_size != 0x40000) ||
        nrio_pending_logical_block >= 62 ||
        nrio_pending_physical_block >= 64 || nrio_old_physical_block >= 64 ||
        source < nrio_nand_data_base || candidate < nrio_nand_data_base ||
        (uint64_t)source + bytes > nrio_nand_end ||
        (uint64_t)candidate + bytes > nrio_nand_end) return false;

    const uint32_t boundary = nrio_pending_page_count * XULU_MAP_PAGE_BYTES;
    const uint32_t pending = nrio_physical_block_table[nrio_pending_physical_block];
    const uint32_t old = nrio_physical_block_table[nrio_old_physical_block];
    const uint32_t from = (source - nrio_nand_data_base) / block_size;
    const uint32_t to = (candidate - nrio_nand_data_base) / block_size;
    const uint32_t offset = source % block_size;
    if (offset != candidate % block_size || offset + bytes > block_size) return false;
    const bool prefix = from == pending && to == old && offset + bytes == boundary;
    const bool suffix = from == old && to == pending && offset == boundary;
    if (!prefix && !suffix) return false;

    // Direct page reads invalidate the driver's cached NAND row.
    nrio_cached_logical_page = UINT32_MAX;
    for (uint32_t at = 0; at < bytes; at += XULU_MAP_PAGE_BYTES) {
        if (!read_slot_page(context, source + at, data[0], spare[0]) ||
            !read_slot_page(context, candidate + at, data[1], spare[1]) ||
            memcmp(data[0], data[1], sizeof(data[0]))) return false;
        // ARM7 uses the ECC bytes at +8 when it loads executable sectors.
        for (unsigned i = 0; i < 4; ++i)
            if ((spare[0][i * 4 + 2] ^ spare[1][i * 4 + 2]) & 0xffffff) return false;
        // Require a real source page, not two floating-bus FF replies.
        const uint8_t *marker = (const uint8_t *)spare[0];
        if (marker[11] != nrio_pending_logical_block ||
            (marker[0] != 0x55 && marker[2] != 0x55) ||
            (marker[1] != 0xaa && marker[3] != 0xaa)) return false;
    }
    return true;
}

static bool write_slot_page(void *context, uint32_t address, const uint32_t *data)
{
    (void)context;
    uint32_t spare[16];
    memset(spare, 0xff, sizeof(spare));
    nrio_set_nand_address(address);
    for (unsigned i = 0; i < 4 && !nrio_bus_fault; ++i)
        nrio_write_nand_sector_raw((const uint8_t *)(data + i * 128), i);
    nrio_finish_nand_write(spare);
    return !nrio_bus_fault;
}

static bool erase_slot_block(void *context, uint32_t block)
{
    (void)context;
    nrio_set_nand_address(block);
    nrio_erase_nand_block();
    return !nrio_bus_fault;
}

#if defined(ARM9) && defined(XULU_MENU)
extern void xulu_report_slot(uint32_t slot, uint32_t entries, bool reused);
#endif

#ifdef XULU_MENU
uint32_t dual_upper_slot;
#endif
static uint32_t publish_game_map(const uint32_t *map, uint32_t entries)
{
    // The stock launch window is separate from the live FTL and FAT data.
    const uint32_t erase_bytes = nrio_pages_per_block * XULU_MAP_PAGE_BYTES;
    if (nrio_nand_data_base < XULU_RETAIL_END_SLOTS ||
        nrio_block_table_address < XULU_RETAIL_END_SLOTS) {
        puts("Retail window overlaps FTL.");
        return 0;
    }
    const struct xulu_slot_io io = {NULL, read_slot_page, write_slot_page, erase_slot_block};
#ifdef XULU_MENU
    dual_upper_slot=0;
    if (entries==32768) {
        uint32_t slots[2];
        if (xulu_publish_pair(&io,erase_bytes,nrio_nand_data_base,nrio_nand_end,map,slots)
            !=XULU_SLOT_OK || nrio_bus_fault) return 0;
        dual_upper_slot=slots[1];
        return slots[0];
    }
#endif
    uint32_t preferred;
    bool matched;
    if (xulu_find_stock_slot(&io, erase_bytes, nrio_nand_data_base, nrio_nand_end,
                             map, entries, &preferred, &matched) != XULU_SLOT_OK || nrio_bus_fault)
        return 0;
    if (matched) {
#if defined(ARM9) && defined(XULU_MENU)
        xulu_report_slot(preferred, entries, true);
#endif
        return preferred;
    }
    if (preferred) {
        enum xulu_slot_result result = xulu_publish_stock_slot(&io, preferred, erase_bytes,
            nrio_nand_data_base, nrio_nand_end, map, entries);
        if (result == XULU_SLOT_OK) {
#if defined(ARM9) && defined(XULU_MENU)
            xulu_report_slot(preferred, entries, false);
#endif
            return preferred;
        }
        if (result == XULU_SLOT_INVALID || nrio_bus_fault) return 0;
    }
    for (uint32_t slot = XULU_RETAIL_FIRST_SLOT; slot < XULU_RETAIL_END_SLOTS;
         slot += XULU_RETAIL_SLOT_STEP) {
        if (preferred && (slot & ~(erase_bytes - 1)) == preferred) continue;
        enum xulu_slot_result result = xulu_publish_stock_slot(&io, slot, erase_bytes,
            nrio_nand_data_base, nrio_nand_end, map, entries);
        if (result == XULU_SLOT_OK) {
#if defined(ARM9) && defined(XULU_MENU)
            xulu_report_slot(slot, entries, false);
#endif
            return slot;
        }
        if (result == XULU_SLOT_INVALID || nrio_bus_fault) break;
    }
    return 0;
}
static bool retail_transfer(uint8_t opcode, uint32_t arg, uint32_t flags,
                            uint32_t *data, unsigned words)
{
    if (!nrio_wait_card_idle()) return false;
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = opcode;
    for (unsigned i = 0; i < 4; ++i) REG_CARD_COMMAND[i + 1] = arg >> (24 - i * 8);
    for (unsigned i = 5; i < 8; ++i) REG_CARD_COMMAND[i] = 0;
    REG_ROMCTRL = flags;
    for (unsigned i = 0; i < words; ++i) {
        if (!nrio_wait_card_data()) return false;
        data[i] = REG_CARD_DATA_RD;
    }
    return nrio_wait_card_idle();
}

bool xulu_stock_browser_init(void)
{
    // Stock uDisk ARM9 sends these before filesystem/menu work. This is
    // separate from the EEPROM pair that precedes the SRAM transactions.
    const bool was_arm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    sysSetCardOwner(BUS_OWNER_ARM9);
    uint32_t reply;
    const bool ok = retail_transfer(0x86, 0, 0xaf000000, &reply, 1) &&
                    retail_transfer(0xc1, 0x0fb40000, 0xaf000000, &reply, 1) &&
                    retail_transfer(0xc1, 0x10cf0000, 0xaf000000, &reply, 1);
    sysSetCardOwner(was_arm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
    return ok;
}

enum xulu_slot1_init xulu_stock_slot1_init(bool from_nand)
{
    uint32_t header[128];
    if (from_nand) {
        // The N-Card's boot ROM header is at column 0x400 of NAND page 0.
        // The linked driver has already verified the NAND and its FTL.
        const uint32_t address = nrio_nand_address;
        uint32_t spare[16];
        nrio_set_nand_address(0);
        nrio_read_nand_spare(spare);
        if (!nrio_bus_fault) nrio_read_nand_sector(header, 2);
        nrio_set_nand_address(address);
        nrio_cached_logical_page = UINT32_MAX;
        if (nrio_bus_fault) return XULU_SLOT1_INIT_FAILED;
    } else {
        // A launcher that has already selected data mode can hide the
        // plain header. Probe before the linked driver mounts the cart.
        const bool read = retail_transfer(CARD_CMD_HEADER_READ, 0,
            CARD_ACTIVATE | CARD_nRESET | CARD_CLK_SLOW | CARD_BLK_SIZE(1) |
            CARD_DELAY1(0x1fff) | CARD_DELAY2(0x3f), header, 128);
        if (!read) return XULU_SLOT1_INIT_SKIPPED;
    }
    uint8_t *bytes = (uint8_t *)header;
    if (memcmp(bytes, "DSGBA PA", 8) || memcmp(bytes + 0x0c, "DSGB", 4) || bytes[0x12] != 0 ||
        swiCRC16(0xffff, bytes, 0x15e) != (bytes[0x15e] | bytes[0x15f] << 8))
        return XULU_SLOT1_INIT_SKIPPED;

    // ExpressCard stage 1 at 0x02000624–0x0200065c. The last word is
    // board-specific and comes from the verified boot header at +8.
    if (header[2] != 0x10830000 && header[2] != 0x10430000)
        return XULU_SLOT1_INIT_SKIPPED;
    return xulu_stock_stage1_commands(header[2]) ? XULU_SLOT1_INIT_OK : XULU_SLOT1_INIT_FAILED;
}

bool xulu_stock_stage1_commands(uint32_t setup_word)
{
    if (setup_word != 0x10830000 && setup_word != 0x10430000) return false;
    uint32_t reply;
    return retail_transfer(0x66, 0, 0xa7586000, &reply, 1) &&
           retail_transfer(0xc1, 0x0d210000, 0xa7020000, &reply, 1) &&
           retail_transfer(0xc1, 0x0fb00000, 0xa7020000, &reply, 1) &&
           retail_transfer(0xc1, setup_word, 0xa7020000, &reply, 1);
}

static bool save_transfer(void *context, enum xulu_sram_operation op, const uint8_t frame[8],
                          uint32_t timing, uint32_t *data, unsigned words)
{
    (void)context;
    if (!nrio_wait_card_idle()) return false;
    // Stock opens the SRAM window with C1, then keeps AUXSPI enabled
    // across the data commands, including the paired 87/7E upload.
    if (frame[0] == 0xc1)
        REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    for (unsigned i = 0; i < 8; ++i) REG_CARD_COMMAND[i] = frame[i];
    REG_ROMCTRL = timing;
    for (unsigned i = 0; i < words; ++i) {
        if (!nrio_wait_card_data()) return false;
        if (op == XULU_SRAM_WRITE) REG_CARD_DATA_RD = data[i];
        else data[i] = REG_CARD_DATA_RD;
    }
    return nrio_wait_card_idle();
}

#ifdef XULU_IRAI_PREVIEW
#include "irai-stage.h"
#include "../twl-launch.h"

bool irai_preview_prepare(const char *path, struct xulu_twl_staging *stage,
                          const struct xulu_twl_segment *arm)
{
    const struct xulu_sram_bus bus = {NULL,save_transfer,NULL};
    const bool was_arm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    sysSetCardOwner(BUS_OWNER_ARM9);
    int active=-1;
    const uint8_t *program=(const uint8_t *)arm->staging;
    if (!sdk5_layout_for(program,arm->length) &&
        !sdk5_compact_bank(stage->header,program,arm->length)) {
        sysSetCardOwner(was_arm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
        puts("Unsupported ARM7 save layout.");
        return false;
    }
    uint8_t *image=malloc(BANK_BYTES);
    bool ok=image && irai_preview_storage(path,&bus,image,&active);
#ifdef XULU_IRAI_WRITE
    bool restore=ok && active==IRAI_RESTORE;
    if (restore) active=-1; // bank_restore leaves both halves on NAND
#endif
    if (ok) ok=irai_stage(stage,arm,image,active);
#ifdef XULU_IRAI_WRITE
    if (ok && restore) {
        bool prior=xulu_browser_writes(true);
        ok=irai_restore_banks(image,path);
        xulu_browser_writes(prior);
    }
#endif
    free(image);
    sysSetCardOwner(was_arm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
    return ok;
}
#endif

static bool save_write_stripe(void *context, const u8 first[8], const u8 rest[8],
                              const u32 fifo[128])
{
    (void)context;
    u32 reply;
    return xulu_card_write_sram_stripe(first, rest, fifo, &reply);
}

static bool game_header_hash(const char *path, uint32_t *hash, unsigned *save_type, uint32_t *nand_id)
{
    uint8_t header[0x160];
    FILE *file = fopen(path, "rb");
    bool ok = file && fread(header, 1, sizeof(header), file) == sizeof(header);
    if (file) fclose(file);
    if (!ok || (header[0x12] != 0 && header[0x12] != 2)) {
        puts("Use a DS or DSi-enhanced ROM.\nDSi-exclusive games need DSi.");
        return false;
    }
    if (isDSiMode()) {
        puts("Boot the cart in DS mode.");
        return false;
    }
    *nand_id=xulu_nand_id(header);
    if ((header[0x96] || header[0x97]) && !*nand_id) {
        puts("Unknown NAND save layout.");
        return false;
    }
    *save_type = *nand_id ? 0 : xulu_launch_selector(path, header + 0x0c);
    *hash = UINT32_C(2166136261);
    for (unsigned i = 0; i < sizeof(header); ++i)
        *hash = (*hash ^ header[i]) * UINT32_C(16777619);
    return true;
}

static bool map_file_stat(const char *path, struct stat *st)
{
    return !stat(path, st) && S_ISREG(st->st_mode) && st->st_ino &&
           st->st_size >= 512 && (uint64_t)st->st_size <= XULU_ROM_MAX_BYTES;
}

static bool map_overlay(nrio_launch_read read, void *disk, uint32_t *map,
                        unsigned count, const uint32_t *header, unsigned mask)
{
    struct stat st;
    uint32_t chunks[16], sector[128];
    struct xulu_native_map overlay;
    if (stat(BANK_OVERLAY,&st) || !S_ISREG(st.st_mode) || st.st_size!=BANK_BYTES ||
        !st.st_ino || xulu_collect_rom_lbas(read,disk,st.st_ino,BANK_BYTES,chunks,16,
                                            &overlay)!=NRIO_LAUNCH_CHAIN_OK ||
        !read(disk,chunks[0],(uint8_t *)sector) || memcmp(sector,header,512))
        return false;
    return bank_overlay_map(map,count,header[0x30/4]&~(BANK_CHUNK-1u),chunks,overlay.entries,mask);
}

// Collect FAT addresses before switching from browser I/O to direct NAND I/O.

#ifndef XULU_BRIDGE
#include "b7-padding.inc"
#endif
static bool collect_repairs(const char *path, nrio_launch_read read, void *disk,
                            uint32_t *copies, struct xulu_native_map *fix, uint32_t *modified, char *name)
{
    struct stat st;
    size_t n = strlen(path);
    if (n <= 4 || n >= 256 || path[n-4] != '.') return false;
    memcpy(name, path, n-4);
    const char *available = NULL;
    for (unsigned i=0;i<2;i++) {
        const char *extension = i ? ".FX2" : ".FIX";
        memcpy(name+n-4, extension, 5);
        if (stat(name, &st)) {
            if (errno != ENOENT) return false;
            // A leftover transaction belongs to its own slot. Leave it
            // untouched and try the next filename before giving up.
            if (!available) {
                char transaction[272];
                snprintf(transaction,sizeof transaction,"%s.xulu-new",name);
                if (stat(transaction,&st)) {
                    if (errno != ENOENT) return false;
                    snprintf(transaction,sizeof transaction,"%s.xulu-old",name);
                    if (stat(transaction,&st)) {
                        if (errno != ENOENT) return false;
                        available = extension;
                    }
                }
            }
            continue;
        }
        // Ignore unrelated or incomplete files without overwriting them.
        // The other slot may still hold a verified copy.
        if (!S_ISREG(st.st_mode) || st.st_size <= 0 ||
            st.st_size > MAX_REPAIRS*BANK_CHUNK || st.st_size % BANK_CHUNK) continue;
        struct xulu_native_map part;
        if (!st.st_ino) continue;
        enum nrio_launch_chain_result rc = xulu_collect_rom_lbas(read,disk,st.st_ino,
            st.st_size,copies+fix->entries,MAX_REPAIRS,&part);
        if (rc == NRIO_LAUNCH_CHAIN_IO || rc == NRIO_LAUNCH_CHAIN_CANCELLED) return false;
        if (rc != NRIO_LAUNCH_CHAIN_OK || part.entries != st.st_size/BANK_CHUNK) continue;
        *modified = *modified*33u + st.st_mtime;
        fix->entries += part.entries;
    }
    if (available) memcpy(name+n-4, available, 5);
    else name[0]=0; // Neither file may be replaced.
    return true;
}

static bool read_checked_chunk(uint32_t lba, void *buf, unsigned bytes)
{
    nrio_cached_logical_page = UINT32_MAX;
    if (!bytes || bytes > BANK_CHUNK) return false;
    bool ok = DLDI_ReadSectors(lba,(bytes+511)/512,buf);
    if (ok && bytes < BANK_CHUNK) memset((uint8_t *)buf+bytes,0xff,BANK_CHUNK-bytes);
    nrio_cached_logical_page = UINT32_MAX;
    return ok && !nrio_bus_fault;
}

#ifdef XULU_STANDALONE_TWL
#include "../twl-launch.h"
#endif
#include "b7-verify.inc"

#ifdef XULU_MENU
#include "../../../dual/preflight.inc"
#endif
#ifdef XULU_MENU
#include "../../../dual/validate.h"
#include "b7-overlay.inc"
#ifdef XULU_APFIX
#include "b7-apfix.inc"
#endif
#endif

static uint32_t prepare_b7_map(const char *path, const struct stat *st, bool mounted_nrio, unsigned banked, bool retail, bool native_dsi)
{
#ifdef XULU_MENU
    _Static_assert(XULU_MAP_MAX == 32768, "Dual-map staging needs two complete tables");
    if (st->st_size > 0x10000000 && !retail) return 0;
#else
    // XuluDisk has one 256 MiB window. Reject larger files before any I/O.
    if (st->st_size > XULU_ROM_MAX_BYTES) return 0;
#endif
#ifdef XULU_APFIX
    char autoCache[32]={0};
    if (retail && !ap_prepare(path,st->st_size,autoCache,(struct xov_policy){banked,native_dsi})) {
        puts("Cannot prepare data overlay.\nCheck space or use .NOAP");
        return 0;
    }
#endif
    (void)native_dsi;
    uint32_t *map = malloc(XULU_MAP_MAX * sizeof(*map));
    if (!map) {
        puts("Not enough memory.");
        return 0;
    }
    uint32_t stock_slot = 0;
    const uint32_t bytes = st->st_size;
    const bool wasArm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    const DISC_INTERFACE *disk = mounted_nrio ? NULL : dldiGetInternal();
    const bool force = (keysHeld() & KEY_L) != 0;
#ifdef XULU_MENU
    extern bool xulu_check_game_data(void);
    const bool check_data = xulu_check_game_data();
#else
    const bool check_data = true;
#endif
    bool second = false;
    unsigned created = 0;
#ifndef XULU_BRIDGE
    bool pad_created=false;
#else
    (void)retail;
#endif
    struct b7_cache *carry = NULL;
rebuild: ;
    XULU_STEP("Reading N-Card FAT...");
    struct xulu_native_map result = {0};
    const nrio_launch_read read = mounted_nrio ? read_linked_nrio
                                : disk && disk->readSectors ? read_sector : NULL;
    enum nrio_launch_chain_result status = read
        ? xulu_collect_rom_lbas(read, (void *)disk, st->st_ino, bytes,
                                map, XULU_MAP_MAX, &result)
        : NRIO_LAUNCH_CHAIN_IO;
    if (status == NRIO_LAUNCH_CHAIN_OK) {
        uint32_t lba = map[0];
        uint32_t header[128], sector[128];
        FILE *file = fopen(path, "rb");
        bool ok = file && fread(header, 1, sizeof(header), file) == sizeof(header);
        if (file) fclose(file);
        if (!ok || !read((void *)disk, lba, (uint8_t *)sector) || memcmp(header, sector, sizeof(header))) {
            puts("File and cart map disagree.\nCheck the game copy.");
            goto done;
        }
#ifndef XULU_BRIDGE
        unsigned capacity=retail && (bytes>0x10000000 || ((const uint8_t *)header)[0x14]<=11) ? padding_entries((const uint8_t *)header,bytes) : 0;
        uint32_t pad_lba=0, pad=0;
        bool have_pad=false;
        if (capacity) {
            bool prior=pad_created;
            have_pad=padding_lba(read,(void *)disk,&pad_lba,&pad_created);
            if (!prior && pad_created) goto rebuild;
        }
#endif
        // Fingerprint the original file before overlay substitution or FTL translation.
        uint32_t chain = banked ? b7_hash(map, result.entries * sizeof(*map)) : 0;
#ifdef XULU_MENU
        const char *source=path;
#ifdef XULU_APFIX
        if (*autoCache) source=autoCache;
#endif
        if (retail && !xov_apply(source,read,(void *)disk,header,bytes,map,&chain,(struct xov_policy){banked,native_dsi})) {
            puts("Invalid .XOV overlay.\nRemove or rebuild the cache.");
            goto done;
        }
#endif
        if (banked && !map_overlay(read,(void *)disk,map,result.entries,header,banked)) {
            puts("Cannot verify SYSTEM.SDB map.");
            goto done;
        }
        static uint32_t copies[2*MAX_REPAIRS];
        struct xulu_native_map fix = {0};
        uint32_t modified = 0;
        char fix_name[256];
        // FAT reads must precede direct NAND access. Ignore an unrelated
        // sidecar on ordinary titles unless a split actually needs repair.
        bool pool_ok = collect_repairs(path, read, (void *)disk, copies, &fix, &modified, fix_name);
        sysSetCardOwner(BUS_OWNER_ARM9);
        if (!mounted_nrio && !DLDI_Startup()) {
            puts("Could not start NRIO mapping.");
            goto done;
        }
        if (!DLDI_ReadSectors(lba, 1, sector) || memcmp(header, sector, sizeof(header))) {
            if (!mounted_nrio) DLDI_Shutdown();
            puts("Game header changed on reread.");
            goto done;
        }
        // Discover split chunks on the first pass for every save type.
        // Keep the pre-translation LBAs for checked reads and never retry
        // with a partially translated map.
        struct b7_plan plan = {0};
        uint32_t *logical = malloc(result.entries*sizeof(*logical));
        if (logical) memcpy(logical, map, result.entries*sizeof(*logical));
        plan.logical = logical;
#ifndef XULU_BRIDGE
        if (capacity) {
            if (have_pad) pad=padding_address(pad_lba);
            if (pad || bytes>0x10000000) result.entries=(bytes-1)/BANK_CHUNK+1;
        }
#endif
        status = b7_discover(map,&result,bytes,physical_sector,equal_pending_pages);
        if (status == NRIO_LAUNCH_CHAIN_OK) {
            // Ordinary FAT chains can include unused trailing allocation.
            // Preserve the stock extent unless only padding needs a redirect.
            const unsigned needed = (bytes-1)/BANK_CHUNK+1;
#ifndef XULU_BRIDGE
#ifdef XULU_MENU
            if (capacity && bytes>0x10000000 && !pad) {
                pad=padding_from_game(map,bytes/BANK_CHUNK);
                if (!pad || nrio_bus_fault) {
                    puts(nrio_bus_fault ? "NAND read failed in padding." :
                        have_pad ? "XULUPAD.BIN failed verification." : "Cannot map DSYSTEM/XULUPAD.BIN.");
                    puts("Check cart space and FAT.\nKeep the ROM and save.");
                    free(logical);
                    if (!mounted_nrio) DLDI_Shutdown();
                    goto done;
                }
            }
#endif
            // Never point a partial final chunk at the shared FF block.
            // Reuse a clean tail, or ask the verified repair path to pad it.
            if (pad && bytes%BANK_CHUNK && map[needed-1]!=UINT32_MAX &&
                !erased_suffix(map[needed-1],bytes%BANK_CHUNK))
                map[needed-1]=UINT32_MAX;
#endif
            if (!banked) {
                for (unsigned i=needed; i<result.entries; ++i) {
                    if (map[i] == UINT32_MAX) { result.entries=needed; break; }
                }
            }
            bool repairs = banked != 0;
            for (unsigned i=0; !repairs && i<result.entries; ++i)
                repairs = map[i] == UINT32_MAX;
            if (nrio_bus_fault || (repairs && (!logical || !pool_ok ||
                (created && fix.entries < created)))) {
                puts(nrio_bus_fault ? "NAND read failed during mapping." :
                     !logical ? "Not enough RAM for repairs." :
                     !pool_ok ? "Invalid B7 .FIX file." : "New repair file is incomplete.");
                free(logical);
                if (!mounted_nrio) DLDI_Shutdown();
                goto done;
            }
            if (repairs) XULU_STEP("Checking repairs...");
            struct b7_key key = {B7_MAGIC, b7_hash(header, sizeof(header)), bytes,
                st->st_ino, st->st_mtime, result.entries, chain, fix.entries,
                0, modified, banked};
            bool refresh = false;
            if (repairs && (nrio_bus_fault || !verify_repairs(map, copies, &fix, key,
                    b7_scan_mode(banked,check_data,force,second,created),
                    &refresh, !second,
                    &plan, &carry))) {
                free(plan.data);
                free(logical);
                if (XULU_VERBOSE) puts("B7 .FIX verification failed.");
                if (!mounted_nrio) DLDI_Shutdown();
                goto done;
            }
            free(logical);
            if (plan.count) {
                if (!mounted_nrio) DLDI_Shutdown();
                if (!fix_name[0] || fix.entries >= 2*MAX_REPAIRS) {
                    puts("No free repair file.\nKeep .FIX and .FX2 files.\nCheck for unfinished copies.");
                    free(plan.data);
                    goto done;
                }
                if (XULU_VERBOSE) XULU_COUNT("Adding %u chunks to %s\n",plan.count,fix_name+strlen(fix_name)-3);
                else XULU_STEP("Saving repair data...");
                unsigned padded = b7_pad(&plan);
                bool ok = xulu_write_fix(fix_name,plan.data,padded*BANK_CHUNK);
                free(plan.data);
                if (!ok) { puts("Cannot save repair data.\nCheck free space on the cart."); goto done; }
                XULU_STEP("Rechecking repairs...");
                created = fix.entries + padded;
                second = false;
                goto rebuild;
            }
            if (repairs) {
                for (unsigned i=0;i<result.entries;i++) if (map[i]==UINT32_MAX) {
                    puts("Cannot verify the game map.");
                    if (!mounted_nrio) DLDI_Shutdown();
                    goto done;
                }
            }
            if (refresh) {
                if (!mounted_nrio) DLDI_Shutdown();
                second = true;
                goto rebuild;
            }
            // Keep the regular NRIO card timing used by the mounted DSi driver.
            // In DS mode, match the stock XMenu raw map transactions.
            nrio_use_stock_map_transfers(!isDSiMode());
            XULU_STEP("Preparing game map...");
#ifndef XULU_BRIDGE
            // All real chunks and repairs have now been resolved. Padding
            // never enters the source checksum, cache or repair budget.
            if (pad && result.entries==needed)
                while (result.entries<capacity) map[result.entries++]=pad;
#endif
#ifdef XULU_MENU
            if (bytes>0x10000000) {
                if (result.entries!=32768 || !banked) {
                    puts(!banked ? "Missing 4 Mbit ROM overlay." :
                         !capacity ? "Check ROM size and capacity." : "Incomplete upper ROM map.");
                    nrio_use_stock_map_transfers(false);
                    goto done;
                }
                // Upper logical chunks 0 and 1 live in the last two slots.
                // Final three chunks are identical or mapped to verified FF padding.
                map[32766]=map[16384];
                map[32767]=map[16385];
            }
#endif
            stock_slot = publish_game_map(map, result.entries);
            if (!stock_slot) puts("No usable game map slot.\nRun Check Cart in nrioTool.");
            nrio_use_stock_map_transfers(false);
#ifdef XULU_MENU
            if (stock_slot && bytes > 0x10000000) {
                XULU_STEP("Checking both ROM maps...");
                if (!verify_dual_window(map, stock_slot, dual_upper_slot)) {
                    stock_slot = dual_upper_slot = 0;
                    puts("ROM bank read mismatch.\nPower off and retry.\nKeep the ROM and save.");
                }
            }
#endif
        } else free(logical);
        if (!mounted_nrio) DLDI_Shutdown();
    }
    if (stock_slot) goto done;
    switch (status) {
        case NRIO_LAUNCH_CHAIN_OK:
            break;
        case NRIO_LAUNCH_CHAIN_LAYOUT:
            puts("Cannot read this FAT layout.\nRun Check Cart in nrioTool.");
            break;
        case NRIO_LAUNCH_CHAIN_IO:
            puts("Could not read FAT sectors.");
            break;
        default:
            if (result.failure == XULU_MAP_NO_FAILURE) {
                const struct nrio_launch_chain *c = &result.chain;
                puts(c->issue == NRIO_CHAIN_SHORT ? "FAT chain ended early." :
                     c->issue == NRIO_CHAIN_BAD_LINK ? "Invalid FAT cluster link." :
                     c->issue == NRIO_CHAIN_LIMIT ? "FAT chain exceeds map limit." :
                     "Invalid FAT chain.");
                break;
            }
            if (result.failure == XULU_MAP_UNMAPPED) {
                puts("Cannot locate game data.");
                printf("Chunk %lu  LBA %08lX\n", (unsigned long)result.failed_entry,
                       (unsigned long)result.failed_lba);
                puts("Check the ROM in nrioTool.\nKeep your save file.");
            } else puts(result.failure == XULU_MAP_UNALIGNED ? "NAND not 16 KiB aligned." :
                        "Cannot verify the ROM map.");
            break;
    }
done:
    free(carry);
    free(map);
    sysSetCardOwner(wasArm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
    return stock_slot;
}

static bool activate_retail_map(uint32_t slot, unsigned save_type, unsigned overlay)
{
    const u32 select[] = {0x07000000, 0x08000000 | slot, 0x09000000};
    u32 reply;
    for (unsigned i = 0; i < 3; ++i)
    {
        if (!retail_transfer(0xc1, select[i], 0xaf000000, &reply, 1)) return false;
    }

    u32 pair[2];
    if (xulu_native_save_words(save_type, pair))
        for (unsigned i = 0; i < (overlay ? 4u : 2u); ++i)
        {
            if (!retail_transfer(0xc1, pair[i%2], 0xaf000000, &reply, 1)) return false;
        }
    return true;
}

bool xulu_check_nand_id(uint32_t expected)
{
    if (!expected) return true;
    uint32_t reply=0;
    if (retail_transfer(0xb8,0,0xaf000000,&reply,1) && reply==expected) return true;
    puts("No virtual NAND save device.");
    return false;
}

bool xulu_select_twl_rom_map(const char *path, uint32_t bytes, unsigned save_type,
                             bool enhanced, unsigned overlay, uint32_t *selected)
{
    struct stat st;
    if (!map_file_stat(path, &st) || (uint32_t)st.st_size != bytes) {
        puts("Game file changed or missing.");
        return false;
    }
    const uint32_t slot = prepare_b7_map(path, &st, true, overlay, true, enhanced);
    if (!slot) return false;
    XULU_STEP("Starting game...");
    if (!activate_retail_map(slot, save_type, overlay)) {
        puts("Cannot activate the game map.");
        return false;
    }
    if (enhanced) {
        // Keep the verified DSi-enhanced launch sequence.
        u32 reply;
        if (!retail_transfer(0xc1, 0x0fb40000, 0xaf000000, &reply, 1)) {
            puts("Cart did not enter DSi mode.");
            return false;
        }
    }
    *selected = slot;
    return true;
}

static void launch_prompt(void)
{
    puts("\nA or B Back");
    // Don't treat the key used to select the file as an acknowledgement.
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
    do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
}

static bool confirm_launch_without_b7(void)
{
    puts("\nCannot map this homebrew.\nA Run without B7   B Back");
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
    for (;;) {
        swiWaitForVBlank();
        scanKeys();
        if (keysDown() & KEY_B) return false;
        if (keysDown() & KEY_A) return true;
    }
}


bool xulu_finish_pending_native_save(void)
{
    const bool was_arm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    const struct xulu_sram_bus bus = {NULL, save_transfer, save_write_stripe};
    sysSetCardOwner(BUS_OWNER_ARM9);
    const bool saved = xulu_stage_native_save(NULL, &bus, 0);
    sysSetCardOwner(was_arm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
    return saved;
}

#ifndef XULU_BRIDGE
#include "homebrew-save.h"
#include "save-record.h"

__attribute__((noinline))
enum xulu_stage_result xulu_homebrew_save(const char *path, unsigned long size)
{
    const int mode = homebrew_profile(path, size);
    if (mode == HB_NONE) return XULU_STAGE_READY;
    if (mode == HB_INVALID) {
        puts("Check homebrew and .savtype.");
        return XULU_STAGE_ERROR;
    }
    if (mode == HB_MANAGED) {
        char save[XULU_SAVE_PATH_BYTES];
        struct stat st;
        if (!xulu_stock_save_path(path, save) ||
            (stat(save, &st) ? errno != ENOENT :
             !S_ISREG(st.st_mode) || st.st_size != 262144)) {
            puts("Need a 256 KiB save or none.");
            return XULU_STAGE_ERROR;
        }
    }
    XULU_STEP("Homebrew / 2 Mbit Flash");
    puts(mode == HB_RAW ? "Raw SRAM test. No .SAV load.\nTool can overwrite SRAM." :
                         "Load and track a 256 KiB .SAV.\nThis replaces SRAM contents.");
    puts("Back up saves first.\nA Continue   B Cancel");
    const unsigned buttons = KEY_A | KEY_B;
    unsigned choice;
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & buttons);
    do { swiWaitForVBlank(); scanKeys(); choice = keysDown() & buttons; } while (!choice);
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & buttons);
    if (choice != KEY_A) return XULU_STAGE_CANCELLED;
    // Recheck ownership even if an earlier handoff returned to the menu.
    unsigned overlay = 0;
    if (mode == HB_RAW) {
        if (!xulu_finish_pending_native_save()) {
            puts("Previous save still pending.");
            return XULU_STAGE_ERROR;
        }
    } else if (xulu_prepare_retail_save(path, 3, false, &overlay) != XULU_STAGE_READY)
        return XULU_STAGE_ERROR;
    const bool was_arm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    sysSetCardOwner(BUS_OWNER_ARM9);
    u32 pair[2], reply;
    const bool ok = xulu_native_save_words(3, pair) &&
        retail_transfer(0xc1, pair[0], 0xaf000000, &reply, 1) &&
        retail_transfer(0xc1, pair[1], 0xaf000000, &reply, 1);
    sysSetCardOwner(was_arm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
    if (!ok) puts("Save chip setup failed.");
    return ok ? XULU_STAGE_READY : XULU_STAGE_ERROR;
}
#endif

void xulu_launch_homebrew(const char *path, int argc, const char **argv)
{
    struct stat st;
    uint32_t slot = 0;
    const char *device = strchr(path, ':');
    // DS-mode Slot-1 images with a complete sector at 0x8000 can use
    // stock B7, which cannot directly read offsets below 0x8000.
    if (!isDSiMode() && (!device || !strncmp(path, "fat:", 4)) &&
        map_file_stat(path, &st)) {
        // Save the last retail title before switching away from it.
        if (!xulu_finish_pending_native_save()) {
            puts("Previous save not written back.");
            launch_prompt();
            return;
        }
        if (st.st_size >= 0x8200) {
            slot = prepare_b7_map(path, &st, linked_ds, false, false, false);
            // Don't silently let an updater use a stale mapping.
            if (!slot && !confirm_launch_without_b7()) return;
        }
#ifndef XULU_BRIDGE
        // Small homebrew can request a save profile independently of B7.
        enum xulu_stage_result saved = xulu_homebrew_save(path, st.st_size);
        if (saved != XULU_STAGE_READY) {
            if (saved != XULU_STAGE_CANCELLED) launch_prompt();
            return;
        }
#endif
    }
    XULU_STEP("Starting homebrew...");
    const eRunNdsRetCode result = slot ? runNdsFileB7(path, argc, argv, slot)
                                    : runNdsFile(path, argc, argv);
    if (result != RUN_NDS_OK) {
#ifndef XULU_BRIDGE
        puts(xulu_loader_error(result));
        if (XULU_VERBOSE) printf("Loader error %i\n",result);
#else
        printf("Start failed. Error %i\n",result);
#endif
        launch_prompt();
    }
}

#ifndef XULU_BRIDGE
bool xulu_confirm_unpatched(void)
{
    XULU_STEP("Unsupported save layout");
    puts("4 Mbit ARM7 patch unavailable.\n"
         "This game may launch, but\n"
         "saving may not work.\n\n"
         "A  Launch anyway\n"
         "B  Return to browser");
    // A held from the file picker is not consent. Prefer Back on a chord
    // and consume the release so the browser does not also go up a folder.
    const unsigned buttons = KEY_A | KEY_B;
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & buttons);
    unsigned choice;
    do { swiWaitForVBlank(); scanKeys(); choice = keysDown() & buttons; } while (!choice);
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & buttons);
    return choice == KEY_A;
}
#endif

enum xulu_stage_result xulu_prepare_retail_save(const char *path, unsigned save_type, bool enhanced, unsigned *overlay)
{
    const bool was_arm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    const struct xulu_sram_bus bus = {NULL, save_transfer, save_write_stripe};
    sysSetCardOwner(BUS_OWNER_ARM9);
    const enum xulu_stage_result ok = xulu_stage_launch_save(path, &bus, save_type, enhanced, overlay);
    sysSetCardOwner(was_arm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
    return ok;
}

void xulu_launch_native_game(const char *path)
{
    uint32_t stock_slot = 0;
    uint32_t bytes = 0;
    const bool wasArm7 = (REG_EXMEMCNT & ARM7_OWNS_CARD) != 0;
    uint32_t header_hash = 0;
    unsigned save_type = 0;
    XULU_STEP("Reading game header...");
    uint32_t nand_id=0;
    if (!game_header_hash(path, &header_hash, &save_type,&nand_id)) goto prompt;
    struct stat st = {0};
    if (!map_file_stat(path, &st)) {
        puts(st.st_size > XULU_ROM_MAX_BYTES ? XULU_MAP_SIZE_ERROR : "Cannot map this ROM.");
        goto prompt;
    }
    bytes = st.st_size;
#ifdef XULU_MENU
    if(bytes>0x10000000) {
        const char *error=dual_validate(path,bytes,NULL);
        if(error){puts(error);goto prompt;}
        if(save_type!=4){puts("Large ROM needs Flash 4 Mbit.");goto prompt;}
    }
#endif
    unsigned overlay=0;
    const enum xulu_stage_result saved = nand_id ? XULU_STAGE_READY : xulu_prepare_retail_save(path, save_type, false, &overlay);
    if (saved == XULU_STAGE_CANCELLED) return;
    if (saved != XULU_STAGE_READY) goto prompt;
    stock_slot = prepare_b7_map(path, &st, linked_ds, overlay, true, false);
    if (stock_slot) {
        // Stock selects the verified map and final save mode on ARM9,
        // then the ARM7 loader reads the table and opens the raw ROM path.
        sysSetCardOwner(BUS_OWNER_ARM9);
        XULU_STEP("Starting game...");
        if (activate_retail_map(stock_slot, save_type, overlay) && xulu_check_nand_id(nand_id)) {
            do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & KEY_A);
            swiWaitForVBlank();
            xulu_start_status(save_type, overlay);
            runNativeRetail(stock_slot, bytes, header_hash);
        }
        puts("Could not activate retail map.");
    }
    sysSetCardOwner(wasArm7 ? BUS_OWNER_ARM7 : BUS_OWNER_ARM9);
prompt:
    launch_prompt();
}
