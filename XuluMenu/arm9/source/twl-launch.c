#include "twl-launch.h"
#include "../../dual/validate.h"
#ifdef XULU_MENU
#include "cheats.h"
#endif
#include "twl-modcrypt.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <fat.h>
#include <limits.h>
#include <nds.h>
#include <unistd.h>

#include "../nrio-driver/dldi/iointerface.h"
#include "../../common/twl-launch-ipc.h"
#include "../../common/twl-native-boot.h"
#include "native/launch.h"
#include "native/rom-map.h"
#include "native/sdk5-layout.h"
#include "native/save-files.h"
#include "native/save-type.h"
#ifdef XULU_IRAI_PREVIEW
#include "native/irai-preview.h"
#include "native/bw-profile.h"
#include "native/save-record.h"
#endif
#include "nds_loader_arm9.h"
#include "native/compact-stdio.h"
#include "native/launch-status.h"
#ifdef XULU_STANDALONE_TWL
#include "slot1/read_card.h"
#endif

static bool save_writes_enabled;
static const char *mount_error;
#ifndef XULU_STANDALONE_TWL
static enum xulu_slot1_init slot1_init;
static bool slot1_header_from_nand;

static bool start_twl_cart(void)
{
    if (!DLDI_Startup()) return false;
    if (slot1_init != XULU_SLOT1_INIT_SKIPPED) return true;
    slot1_header_from_nand = true;
    slot1_init = xulu_stock_slot1_init(true);
    if (slot1_init == XULU_SLOT1_INIT_OK && !xulu_stock_browser_init())
        slot1_init = XULU_SLOT1_INIT_FAILED;
    // Recover the mount if an optional setup transfer faulted the bus.
    return slot1_init != XULU_SLOT1_INIT_FAILED || DLDI_Startup();
}
#endif

const char *xulu_twl_mount_error(void)
{
    return mount_error;
}

bool xulu_browser_writes(bool enable)
{
    const bool previous=save_writes_enabled;
#ifndef XULU_BANK_CHECK
    save_writes_enabled=enable;
#else
    (void)enable;
#endif
    return previous;
}

static bool write_twl_save_sectors(sec_t sector, sec_t count, const void *buffer)
{
#ifdef XULU_BANK_CHECK
    (void)sector; (void)count; (void)buffer;
    return false;
#else
    return save_writes_enabled && DLDI_WriteSectors(sector, count, buffer);
#endif
}

#ifdef XULU_STANDALONE_TWL
// Initialize once before mounting. A later reset would discard the
// cartridge state established by the browser and save manager.
static bool initialize_slot1(uint32_t *board)
{
    volatile struct xulu_twl_layout_mailbox *mailbox = XULU_TWL_LAYOUT;
    // Match nrioTool's Boot XMenu sequence. Both controllers need
    // initialization, with a single power cycle before either one.
    mount_error = "Slot-1 card missing.";
    if (REG_SCFG_MC & 1u) return false;
    disableSlot1();
    for (unsigned i = 0; i < 25; ++i) swiWaitForVBlank();
    enableSlot1();
    for (unsigned i = 0; i < 15; ++i) swiWaitForVBlank();
    if (REG_SCFG_MC & 1u) return false;
    sysSetCardOwner(BUS_OWNER_ARM7);
    mailbox->ready = 0;
    mailbox->request = XULU_TWL_CARD_INIT_REQUEST;
    DC_FlushRange((const void *)mailbox, sizeof(*mailbox));
    for (unsigned frame = 0; frame < 360; ++frame) {
        swiWaitForVBlank();
        DC_InvalidateRange((const void *)mailbox, sizeof(*mailbox));
        if (mailbox->ready != XULU_TWL_CARD_INIT_DONE) continue;
        const uint32_t status = mailbox->mbk[0];
        *board = mailbox->mbk[1];
        mailbox->request = 0;
        DC_FlushRange((const void *)mailbox, sizeof(*mailbox));
        sysSetCardOwner(BUS_OWNER_ARM9);
        if (!status) {
            const uint32_t arm7_board = *board;
            for (unsigned i = 0; i < 30; ++i) swiWaitForVBlank();
            if (xulu_slot1_enter_data_mode(board)) {
                mount_error = xulu_slot1_startup_stage();
                return false;
            }
            if (*board == arm7_board) return true;
            mount_error = "Slot-1 board IDs differ.";
            return false;
        }
        mount_error = "Cannot initialize the cart.\nPower off and reseat it.";
        return false;
    }
    mount_error = "ARM7 Slot-1 init timed out.";
    return false;
}
#endif

bool xulu_mount_twl_cart(void)
{
    // Use the linked driver. Keep one mount for both browsing and saves
    // so the save path sees the same cart initialization as in DS mode.
    static const DISC_INTERFACE cart = {
        .ioType = 'N' | ('R' << 8) | ('I' << 16) | ('O' << 24),
        .features = FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_SLOT_NDS,
#ifdef XULU_STANDALONE_TWL
        .startup = DLDI_Startup,
#else
        .startup = start_twl_cart,
#endif
        .isInserted = DLDI_IsInserted,
        .readSectors = DLDI_ReadSectors,
        .writeSectors = write_twl_save_sectors,
        .clearStatus = DLDI_ClearStatus,
        .shutdown = DLDI_Shutdown,
    };
    sysSetCardOwner(BUS_OWNER_ARM9);
    mount_error = "N-Card mount failed.";
#ifdef XULU_STANDALONE_TWL
    uint32_t setup_word;
    if (!initialize_slot1(&setup_word)) return false;
    if (!xulu_stock_stage1_commands(setup_word) || !xulu_stock_browser_init()) {
        mount_error = "Stock N-Card setup failed.";
        return false;
    }
#else
    slot1_header_from_nand = false;
    slot1_init = xulu_stock_slot1_init(false);
    (void)xulu_stock_browser_init();
#endif
    mount_error = "N-Card mount failed.";
    return fatMountSimple("fat", &cart) && chdir("fat:/") == 0;
}

bool xulu_write_fix(const char *name, const uint8_t *data, unsigned bytes)
{
    save_writes_enabled = true;
    bool ok = xulu_create_fix(name,data,bytes);
    save_writes_enabled = false;
    return ok;
}

bool xulu_finish_twl_save(void)
{
    save_writes_enabled = true;
    const bool saved = xulu_finish_pending_native_save();
    save_writes_enabled = false;
    return saved;
}

static enum xulu_stage_result prepare_twl_save(const char *path, unsigned save_type, bool enhanced, unsigned *overlay)
{
    // Keep launch paths out of DTCM. The libfat rename path and the save
    // journal share the ARM9 stack with the linked driver's zone tables.
    // Only the foreground launcher owns this buffer.
    static char absolute[PATH_MAX];
    if (!getcwd(absolute, sizeof absolute)) {
        puts("Could not resolve N-Card folder.");
        return XULU_STAGE_ERROR;
    }
    size_t length = strlen(absolute);
    bool separator = length && absolute[length-1]!='/';
    if (length + separator >= sizeof absolute ||
        strlen(path) >= sizeof absolute - length - separator) {
        puts("Game save path is too long.");
        return XULU_STAGE_ERROR;
    }
    if (separator) absolute[length++]='/';
    strcpy(absolute+length,path);
    save_writes_enabled = true;
    const enum xulu_stage_result saved = xulu_prepare_retail_save(absolute, save_type, enhanced, overlay);
    save_writes_enabled = false;
#ifndef XULU_STANDALONE_TWL
    if (saved == XULU_STAGE_ERROR && XULU_VERBOSE) {
        if (slot1_init == XULU_SLOT1_INIT_SKIPPED) puts("Stock Slot-1 setup skipped.");
        if (slot1_init == XULU_SLOT1_INIT_OK)
            puts(slot1_header_from_nand ? "Stock setup sent via NAND header." : "Stock Slot-1 setup sent.");
        if (slot1_init == XULU_SLOT1_INIT_FAILED) puts("Stock Slot-1 setup incomplete.");
    }
#endif
    return saved;
}

static uint32_t read_le32(const uint8_t *field)
{
    return field[0] | (uint32_t)field[1] << 8 |
           (uint32_t)field[2] << 16 | (uint32_t)field[3] << 24;
}

static bool read_twl_arm7(struct xulu_twl_layout_mailbox *snapshot)
{
    // Publish a fresh request in one aligned cache line. ARM7 writes
    // the status word after the data. Invalidate ARM9's cached copy
    // before checking the reply, including the very first poll.
    volatile struct xulu_twl_layout_mailbox *mailbox = XULU_TWL_LAYOUT;
    mailbox->ready = 0;
    mailbox->request = XULU_TWL_LAYOUT_REQUEST;
    DC_FlushRange((const void *)mailbox, sizeof(*mailbox));
    bool replied = false;
    for (unsigned frame = 0; frame < 60; ++frame) {
        swiWaitForVBlank();
        DC_InvalidateRange((const void *)mailbox, sizeof(*mailbox));
        if (mailbox->ready == XULU_TWL_LAYOUT_READY) {
            replied = true;
            break;
        }
    }

    if (replied) {
        for (unsigned i = 0; i < 3; ++i) snapshot->mbk[i] = mailbox->mbk[i];
        snapshot->scfg_ext = mailbox->scfg_ext;
        snapshot->dsi_mode = mailbox->dsi_mode;
    }
    mailbox->request = 0;
    DC_FlushRange((const void *)mailbox, sizeof(*mailbox));
    return replied;
}

static bool read_twl_header(const char *path, struct xulu_twl_staging *stage)
{
    FILE *rom = fopen(path, "rb");
    if (!rom) return false;
    stage->magic = 0;
    const long size = fseek(rom, 0, SEEK_END) == 0 ? ftell(rom) : -1;
    const bool ok = size >= 0x1000 && (uint64_t)size <= UINT32_MAX &&
                    !fseek(rom, 0, SEEK_SET) &&
                    fread(stage->header, 1, sizeof(stage->header), rom) == sizeof(stage->header);
    stage->size = ok ? (uint32_t)size : 0;
    return fclose(rom) == 0 && ok;
}

static bool read_twl_stage(const char *path, struct xulu_twl_staging *stage,
                           const struct xulu_twl_segment images[4])
{
    FILE *rom = fopen(path, "rb");
    if (!rom) return false;
    struct xulu_twl_modcrypt crypto;
    bool ok = xulu_twl_modcrypt_init(&crypto, stage->header, stage->size);
    if (ok) {
        stage->sample_offset = images[2].offset & ~511u;
        ok = stage->sample_offset >= 0x8000 &&
             stage->sample_offset <= stage->size - sizeof(stage->raw_sample) &&
             !fseek(rom, stage->sample_offset, SEEK_SET) &&
             fread(stage->raw_sample, 1, sizeof(stage->raw_sample), rom) == sizeof(stage->raw_sample);
    }
    const unsigned count = 4;
    for (unsigned i = 0; ok && i < count; ++i) {
        XULU_COUNT("Loading DSi segment %u/4\n", i+1);
        const struct xulu_twl_segment *image = &images[i];
        uint8_t *target = (uint8_t *)image->staging;
        ok = !fseek(rom, image->offset, SEEK_SET) &&
             fread(target, 1, image->length, rom) == image->length;
        if (ok) {
            xulu_twl_modcrypt_apply(&crypto, image->offset, target, image->length);
            stage->hashes[i] = xulu_twl_checksum(target, image->length);
            DC_FlushRange(target, image->length);
        }
    }
    if (fclose(rom)) ok = false;
    return ok;
}

// Stage the DS pair while the menu owns the filesystem. Never load the
// optional DSi segments on this path.
enum xulu_twl_result xulu_launch_twl_homebrew(const char *path, bool force_ds, unsigned argc, const char **argv)
{
    XULU_STEP("Loading homebrew...");
    struct xulu_twl_staging *stage = (struct xulu_twl_staging *)XULU_TWL_STAGE_BASE;
    struct xulu_twl_segment images[4];
    struct xulu_twl_layout_mailbox arm7;
    if (!read_twl_arm7(&arm7) || !arm7.dsi_mode || !(arm7.scfg_ext & BIT(15))) {
        puts("ARM7 DSi RAM is unavailable.");
        return XULU_TWL_FAILED;
    }
    if (!read_twl_header(path, stage)) {
        puts("Cannot read homebrew header.");
        return XULU_TWL_FAILED;
    }
    if (stage->header[0x12]==3) {
        puts("DSi-only header.\nUse a DS-compatible .nds build.");
        return XULU_TWL_FAILED;
    }
    const bool enhanced = !force_ds && xulu_twl_homebrew_layout(stage, images);
    const unsigned count = enhanced ? 4 : 2;
    if (!enhanced && !xulu_ds_homebrew_layout(stage, images)) {
        puts("Invalid DS homebrew layout.");
        return XULU_TWL_FAILED;
    }
    if (argc) {
        // The ARM7 handoff copies the entire NUL-separated argument vector.
        size_t used=0;
        for (unsigned i=0;i<argc;i++) {
            size_t len=strlen(argv[i])+1;
            if (len>sizeof(stage->raw_sample)-used) {
                puts("Homebrew arguments too long.");
                return XULU_TWL_FAILED;
            }
            memcpy(stage->raw_sample+used,argv[i],len);
            used+=len;
        }
        stage->sample_offset=used;
    } else {
        char cwd[PATH_MAX];
        if (!getcwd(cwd, sizeof(cwd))) { puts("Cannot resolve folder."); return XULU_TWL_FAILED; }
        int n = snprintf((char *)stage->raw_sample, sizeof(stage->raw_sample), "%s%s%s",
                         cwd, cwd[0] && cwd[strlen(cwd)-1] == '/' ? "" : "/", path);
        if (n <= 0 || (size_t)n >= sizeof(stage->raw_sample)) {
            puts("Homebrew path too long.");
            return XULU_TWL_FAILED;
        }
        stage->sample_offset = (uint32_t)n + 1; // bytes in argv[0], including NUL
    }
    FILE *file = fopen(path, "rb");
    if (!file) { puts("Cannot open homebrew."); return XULU_TWL_FAILED; }
    bool ok = true;
    for (unsigned i = 0; ok && i < count; ++i) {
        const struct xulu_twl_segment *img = &images[i];
        ok = !fseek(file, img->offset, SEEK_SET) &&
             fread((void *)img->staging, 1, img->length, file) == img->length;
    }
    if (fclose(file) || !ok) { puts("Cannot read homebrew."); return XULU_TWL_FAILED; }
    if (!patchStagedHomebrew((u8 *)images[0].staging, images[0].length, images[0].target)) {
        puts("Homebrew DLDI patch failed.");
        return XULU_TWL_FAILED;
    }
    for (unsigned i = 0; i < count; ++i)
        stage->hashes[i] = xulu_twl_checksum((const u8 *)images[i].staging, images[i].length);
#ifndef XULU_BRIDGE
    save_writes_enabled = true;
    const enum xulu_stage_result ready = xulu_homebrew_save((const char *)stage->raw_sample, stage->size);
    save_writes_enabled = false;
    if (ready == XULU_STAGE_CANCELLED) return XULU_TWL_CANCELLED;
    if (ready != XULU_STAGE_READY) return XULU_TWL_FAILED;
#endif
    stage->magic = XULU_DS_HOMEBREW_MAGIC;
    // runNativeTwlRetail flushes the entire cache before releasing ARM7.
    XULU_STEP("Starting homebrew...");
    runNativeTwlRetail(XULU_DS_HOMEBREW_SLOT, stage->size,
                       xulu_twl_checksum(stage->header, enhanced ? sizeof(stage->header) : 0x160), enhanced);
    return XULU_TWL_FAILED;
}

enum xulu_twl_result xulu_launch_twl(const char *path, bool enhanced)
{
    XULU_STEP("Reading game header...");
    struct xulu_twl_layout_mailbox arm7;
    if (!read_twl_arm7(&arm7) || !arm7.dsi_mode || !(arm7.scfg_ext & BIT(15))) {
        puts("ARM7 DSi RAM is unavailable.");
        return XULU_TWL_FAILED;
    }
    struct xulu_twl_staging *stage = (struct xulu_twl_staging *)XULU_TWL_STAGE_BASE;
    struct xulu_twl_segment images[4];
    // Check the actual file length before preparing a new save or staging
    // any game binaries. The header capacity can include trimmed padding.
    if (!read_twl_header(path, stage)) {
        puts("Could not read game header.");
        return XULU_TWL_FAILED;
    }
    const uint32_t nand_id=xulu_nand_id(stage->header);
    if ((stage->header[0x96] || stage->header[0x97]) && !nand_id) {
        puts("Unknown NAND save layout.");
        return XULU_TWL_FAILED;
    }
    if (stage->size>0x10000000) {
#ifdef XULU_MENU
        if (!dual_lookup(xulu_twl_word(stage->header+12))) {
            puts(XULU_MAP_SIZE_ERROR);
            return XULU_TWL_FAILED;
        }
        if(!enhanced && ar_selected.count && ar_native) {
            puts("Large ROMs require DS mode.");
            return XULU_TWL_FAILED;
        }
        const char *error=dual_validate(path,stage->size,stage->header);
        if(error){puts(error);return XULU_TWL_FAILED;}
#else
        return XULU_TWL_FAILED;
#endif
    }
#ifdef XULU_IRAI_PREVIEW
    const bool pokemon = bw_title(stage->header+12)!=NULL;
#ifndef XULU_IRAI_MENU
    if (pokemon) enhanced=true;
#endif
    unsigned native_type=enhanced && !nand_id?xulu_launch_selector(path,stage->header+12):0;
    if(enhanced && stage->size>0x10000000 && native_type!=4) {
        puts("Large ROM needs Flash 4 Mbit.");
        return XULU_TWL_FAILED;
    }
    const bool preview = enhanced && (pokemon || native_type==4);
#if defined(XULU_MENU) && defined(XULU_IRAI_WRITE)
    if (pokemon && enhanced && stage->header[18]==2 && native_type==4 &&
        bw_needs_first_save(path,stage->header+12)) {
        XULU_STEP("First save needs DS mode");
        puts("Name your trainer and save.\nReopen XuluMenu before DSi.");
        return XULU_TWL_OFFER_DS;
    }
#endif
#ifdef XULU_IRAI_MENU
#ifdef XULU_MENU
    if (enhanced && ar_selected.count && (!ar_native || !preview || native_type!=4)) {
        puts("DSi codes need 4 Mbit mode.\nClear codes or use DS mode.");
        return XULU_TWL_FAILED;
    }
#endif
    if (stage->header[18]==3 && ((!preview && !nand_id) || !xulu_twl_only_cart(stage->header))) {
        puts("Unsupported DSi cart layout.");
        return XULU_TWL_FAILED;
    }
    if (preview && (stage->header[0x96] || stage->header[0x97])) {
        puts("Cartridge NAND save unsupported.");
        return XULU_TWL_FAILED;
    }
    if (pokemon && enhanced && !bw_supported(path,stage->header+12,stage->header[30],stage->size)) {
        puts("This version needs DS mode.\nPress X and choose DS.");
        return XULU_TWL_FAILED;
    }
#endif
#endif
    if (!xulu_twl_layout(stage, images, enhanced)) {
        puts("Could not prepare game header.");
        return XULU_TWL_FAILED;
    }
    const uint8_t *header = stage->header;
    unsigned save_type = 0;
    unsigned overlay=0;
    if (!enhanced) {
        // Keep the stock DS save sequence ahead of bulk ROM reads.
        save_type = (header[0x96] || header[0x97]) ? 0 : xulu_launch_selector(path, header + 0x0c);
        if (stage->size>0x10000000 && save_type!=4) {
            puts("512 MiB profile needs a 4 Mbit save.");
            return XULU_TWL_FAILED;
        }
        const enum xulu_stage_result saved = nand_id ? XULU_STAGE_READY : prepare_twl_save(path, save_type, enhanced, &overlay);
        if (saved == XULU_STAGE_CANCELLED) return XULU_TWL_CANCELLED;
        if (saved != XULU_STAGE_READY) {
            puts("Could not prepare game save.");
            return XULU_TWL_FAILED;
        }
    }
    if (enhanced && !read_twl_stage(path, stage, images)) {
        puts("Could not stage game.");
        return XULU_TWL_FAILED;
    }
    if (enhanced) {
        // A malformed ARM7i relocation list can send the SDK startup loop
        // outside RAM, even for games using ordinary EEPROM. Only apply
        // these record bounds to identified SDK layouts, after staging.
        const uint8_t *arm=(const uint8_t *)images[1].staging;
        if (!sdk5_startup_safe(arm,images[1].length,&images[3],
                               (const uint8_t *)images[3].staging)) {
            if (sdk5_repeated_pages((const uint8_t *)images[3].staging,images[3].length))
                puts("DSi program repeats one page.\nCheck your backup.");
            else
                puts("Invalid DSi memory layout.");
            if (header[18]==2 && !header[0x96] && !header[0x97] &&
                xulu_twl_layout(stage,images,false)) return XULU_TWL_OFFER_DS;
            puts("Check your game backup.");
            return XULU_TWL_FAILED;
        }
        const u32 arm9[] = {REG_MBK6, REG_MBK7, REG_MBK8};
        for (unsigned i = 0; i < 3; ++i) {
            if (arm9[i] != read_le32(header + 0x194 + 4 * i) ||
                arm7.mbk[i] != read_le32(header + 0x1a0 + 4 * i)) {
                puts("Game needs other DSi memory banks.");
                return XULU_TWL_FAILED;
            }
        }
        const volatile u32 *bank = (const volatile u32 *)REG_MBK1;
        for (unsigned i = 0; i < 5; ++i) {
            if (bank[i] != read_le32(header + 0x180 + 4 * i)) {
                puts("Shared DSi memory differs.");
                return XULU_TWL_FAILED;
            }
        }
#ifdef XULU_IRAI_PREVIEW
        save_type=native_type;
        if (preview) {
            XULU_STEP("Checking 4 Mbit save...");
            if (save_type!=4 || !irai_preview_prepare(path,stage,&images[1])) {
                puts(pokemon?"Check DS save and ROM layout.":"Check 4 Mbit files and banks.");
                if (!pokemon && header[18]==2) puts("X: choose DS to try DS mode.");
                return XULU_TWL_FAILED;
            }
#ifdef XULU_IRAI_WRITE
            char cwd[XULU_SAVE_PATH_BYTES+4];
            XULU_STEP("Preparing DSi save...");
            const bool prior=xulu_browser_writes(true);
            bool ready=getcwd(cwd,sizeof(cwd)) && irai_trial_begin(cwd,path,header+12);
            xulu_browser_writes(prior);
            if (!ready) {
                puts("DSi save setup stopped.");
                return XULU_TWL_FAILED;
            }
#endif
            DC_FlushRange((void *)images[1].staging,images[1].length);
            overlay=1; // Fetch the worker only. ARM7 comes from the staged copy.
        } else
#else
        save_type=xulu_save_type(header+12);
#endif
        {
            const enum xulu_stage_result saved = nand_id ? XULU_STAGE_READY : prepare_twl_save(path, save_type, enhanced, &overlay);
            if (saved == XULU_STAGE_CANCELLED) return XULU_TWL_CANCELLED;
            if (saved != XULU_STAGE_READY) {
                puts("Could not prepare game save.");
                return XULU_TWL_FAILED;
            }
        }
    }

    uint32_t slot;
    if (!xulu_select_twl_rom_map(path, stage->size, save_type, enhanced, overlay, &slot)) {
        if (XULU_VERBOSE) puts("Could not prepare game map.");
        return XULU_TWL_FAILED;
    }
    if (!xulu_check_nand_id(nand_id)) return XULU_TWL_FAILED;
    stage->magic = XULU_TWL_NATIVE_MAGIC;
    DC_FlushRange(stage, sizeof(*stage));
    xulu_start_status(save_type, overlay);
    runNativeTwlRetail(slot, stage->size, xulu_twl_checksum(header, 0x160), enhanced);
    return XULU_TWL_FAILED;
}

#ifdef XULU_DUAL_PROBE
// Stop before the filesystem, pending save and browser paths.
bool dual_bus_init(void)
{
    uint32_t setup;
    sysSetCardOwner(BUS_OWNER_ARM9);
    return isDSiMode() && initialize_slot1(&setup) &&
           xulu_stock_stage1_commands(setup) && xulu_stock_browser_init();
}
#endif
