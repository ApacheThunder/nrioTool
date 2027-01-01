#include <nds.h>
#include <fat.h>
#include <nds/arm9/dldi.h>
#include <nds/fifocommon.h>
#include <nds/fifomessages.h>
#include <stdio.h>
#include <zlib.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <limits.h>
#include <fcntl.h>
#include <errno.h>

#include <string.h>
#include <unistd.h>

#include "ui/ui.h"
#include "ui/picker.h"
#include "ui/disk-save-view.h"
#include "diagnostics/finish-save.h"
#include "diagnostics/fat-screen.h"
#include "ui/guided-setup.h"
#include "ui/menu-sound.h"
#include "cart/nrio_card.h"
#include "my_sd.h"
#include "nitrofs.h"
#include "tonccpy.h"
#include "read_card.h"
#include "nds_card.h"
#include "cart/launch_engine.h"
#include "dump-cart/srl-dump.h"
#include "dump-cart/nand-dump.h"
#include "dump-cart/full-dump.h"
#include "cart/slot2-usb.h"
#include "cart/slot1-watch.h"
#include "../nrio-driver/ftl/read-stats.h"
#include "udisk/menu/udisk-setup.h"
#include "udisk/runtime.h"
#include "file-browser/file-browser.h"
#include "udisk/update-file.h"
#include "ui/button-legend.h"
#include "common/assets/gm9-bundle.h"
#include "recovery/cold-recovery.h"
#include "../../common/card-init-ipc.h"
extern "C" {
#include "file-browser/file-transfer.h"
#include "diagnostics/boot-report.h"
#include "cart/cart-probe.h"
#include "cart/cart-dldi.h"
extern u32 nrio_sector_capacity;
#include "dump-cart/rom-dump-ui.h"
#include "recovery/region-recovery.h"
#include "recovery_nand/raw_nand.h"
}
extern "C" const u8 usb_mount_bin[] __attribute__((weak));
extern "C" const u8 usb_mount_bin_end[] __attribute__((weak));

#define SECTOR_SIZE 512

#define STAGE1OFFSET (u32)0x400
#define STAGE1SECTORCOUNT 22


// libnds ARM7 reads the running DSi header's appflags while polling
// touch. Do not use either live application header as cartridge scratch.
alignas(32) static sNDSHeaderExt cartHeader;

DTCM_DATA volatile bool autoBootCart = false;
DTCM_DATA volatile bool SCFGUnlocked = false;
DTCM_DATA volatile bool ErrorState = false;
DTCM_DATA volatile bool fatMounted = false;
DTCM_DATA volatile bool nitroFSMounted = false;
DTCM_DATA volatile bool sdMounted = false;
DTCM_DATA volatile bool wasDSi = false;
DTCM_DATA volatile bool WarningPosted = false;


static nrio_srl_layout srlLayout;
static bool rawNandAvailable;

ITCM_CODE void SetSCFG() {
	if (REG_SCFG_EXT & BIT(31)) {
		REG_SCFG_EXT &= ~(1UL << 14);
		REG_SCFG_EXT &= ~(1UL << 15);
		for (int i = 0; i < 10; i++) { while(REG_VCOUNT!=191); while(REG_VCOUNT==191); }
	}
}

void DoWait(int waitTime = 30) {
	if (waitTime > 0)for (int i = 0; i < waitTime; i++) { swiWaitForVBlank(); }
}

static void MessagePage(const char *title, const char *message, bool fatal=false) {
    OperationPage(false,title,message,fatal ? "A  Exit" : "A / B  Back",nullptr);
    do { swiWaitForVBlank(); scanKeys(); }
    while (!(keysDown() & (fatal ? KEY_A : KEY_A | KEY_B)));
    WorkspaceEnd();
}

void DoFATerror(bool fatal, bool sd) {
    ErrorState=fatal;
    MessagePage("Storage unavailable",sd ? "Cannot open the DSi SD.\nPower off and reseat the SD." :
                "Cannot open FAT storage.\nCheck the launcher and card.",fatal);
}

void DoError(const char *message, bool fatal=true) {
    ErrorState=fatal;
    MessagePage("Operation stopped",message,fatal);
}

u32 CardInit(bool SkipSlotReset = false) {
	if (!nrio_slot1_allowed()) return 1;
	if (!wasDSi) consoleClear();
	DoWait(30);
	if (!wasDSi) {
		printf("Cart reset required!\n\nPlease eject and\nreinsert Cart.\n\n");
		printf("Press A when finished....\n");
		DoWait();
		while(1) {
			swiWaitForVBlank();
			scanKeys();
			if(keysDown() & KEY_A)break;
		}
	}
	if (!nrio_slot1_allowed()) return 1;
	const u32 status = cardInit(&cartHeader, SkipSlotReset);
	nrio_note_rom_probe(status);
	if (status == CARD_INIT_NOT_NCARD) nrio_cart_probe_note_foreign();
	if (status) return status;
	u32 CardType;
	memcpy(&CardType,cartHeader.gameTitle + 8,sizeof CardType);
	InitCartNandReadMode(CardType);
	DoWait();
	return 0;
}

static const DISC_INTERFACE *GetSlot2Storage() {
	const DISC_INTERFACE *storage = dldiGetInternal();
	const u32 required = FEATURE_SLOT_GBA | FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE;
	const u32 mask = required | FEATURE_SLOT_NDS;
	return storage && (storage->features & mask) == required ? storage : nullptr;
}

static const char *launchPath;

void MountFATDevices(bool mountSD = true) {
	if (wasDSi) {
		if (mountSD && !sdMounted) {
			// Important to set this else SD init will hang/fail!
			fifoSetValue32Handler(FIFO_USER_04, sdStatusHandler, nullptr);
			DoWait();
			sdMounted = fatMountSimple("sd", __my_io_dsisd());
		}
		if (sdMounted && !nitroFSMounted) {
			if (launchPath && !strncmp(launchPath, "sd:/", 4)) nitroFSMounted = nitroFSInit(launchPath);
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("sd:/title/00030004/44534e52/content/00000000.app");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("sd:/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("sd:/nds/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("sd:/_nds/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("sd:/homebrew/nrioTool.nds");
		}
	} else {
		if (!fatMounted) {
			const DISC_INTERFACE *slot2 = GetSlot2Storage();
			if (slot2) {
				sysSetCartOwner(BUS_OWNER_ARM9);
				fatMounted = fatMountSimple("fat", slot2);
			} else {
				fatMounted = fatInitDefault();
			}
		}
		if (fatMounted && !nitroFSMounted) {
			if (launchPath && !strncmp(launchPath,"fat:/",5)) nitroFSMounted = nitroFSInit(launchPath);
			if (!nitroFSMounted)if (launchPath && !strncmp(launchPath,"fat:/",5)) nitroFSMounted = nitroFSInit(launchPath);
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/nds/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/_nds/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/homebrew/nrioTool.nds");
		}
	}
	
}

static void UpdateFileProgress(size_t remaining) {
    if (remaining % 128) return;
    char body[96];
    snprintf(body,sizeof body,"update_converted.bin\nSectors remaining\t%lu",(unsigned long)remaining);
    OperationPage(false,"Building update file",body,"Please wait",nullptr);
}

void DoUpdateConvert() {
    OperationPage(false,"Build update file","Read nrioFiles/update.bin\nCreate update_converted.bin\nNo firmware will be written.","A  Build","B  Back");
    for (;;) {
        swiWaitForVBlank();
        scanKeys();
        if (keysDown() & KEY_B) { WorkspaceEnd(); return; }
        if (keysDown() & KEY_A) break;
    }
	if ((wasDSi && !sdMounted) || (!wasDSi && !fatMounted)) {
		MountFATDevices(wasDSi);
		if ((wasDSi && !sdMounted) || (!wasDSi && !fatMounted)) {
			DoFATerror(true, wasDSi);
			return;
		}
	}

	const char *source = sdMounted ? "sd:/nrioFiles/update.bin" : "fat:/nrioFiles/update.bin";
	const char *dest = sdMounted ? "sd:/nrioFiles/update_converted.bin"
	                            : "fat:/nrioFiles/update_converted.bin";
	const char *temp = sdMounted ? "sd:/nrioFiles/NRIOUPD.TMP" : "fat:/nrioFiles/NRIOUPD.TMP";
	FILE *src = fopen(source, "rb");
	if (!src) { DoError("Could not open update.bin.", false); return; }
	long bytes = fseek(src, 0, SEEK_END) ? -1 : ftell(src);
	if (bytes <= 0 || !udisk_update_file_size((size_t)bytes) || fseek(src, 0, SEEK_SET)) {
		fclose(src);
		DoError("Invalid update.bin size.", false);
		return;
	}

	int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL, 0666);
	if (fd < 0) {
		fclose(src);
		DoError("Could not create NRIOUPD.TMP.", false);
		return;
	}
	FILE *output = fdopen(fd, "wb");
	OperationPage(false,"Building update file","Preparing update_converted.bin","Please wait",nullptr);
	bool ok = output && udisk_build_update_file(src, output, (size_t)bytes, UpdateFileProgress);
	if (output) {
		if (fclose(output)) ok = false;
	} else {
		close(fd);
	}
	fclose(src);
	if (!ok) {
		unlink(temp);
		DoError("Update file write failed.", false);
		return;
	}

	OperationPage(false,"Saving update file","update_converted.bin","Please wait",nullptr);
	enum nrio_file_result result = nrio_file_transfer(temp, dest, true, true, NULL, NULL);
    char notice[144];
    if (result == NRIO_FILE_RESTORE_FAILED) {
        snprintf(notice,sizeof notice,"Old file saved as %s\nKeep it and NRIOUPD.TMP\nin nrioFiles.",nrio_transfer.backup_name);
        DoError(notice,false);
        return;
    }
    if (result!=NRIO_FILE_OK && result!=NRIO_FILE_OLD_KEPT && result!=NRIO_FILE_SOURCE_KEPT) {
        unlink(temp);
        DoError("Could not save converted file.",false);
        return;
    }
    // A successful move already removed the temporary file.
    const bool leftover=result!=NRIO_FILE_OK && unlink(temp)!=0;
    snprintf(notice,sizeof notice,"Saved update_converted.bin.\n%s%s%sNo firmware was written.",
             result==NRIO_FILE_OLD_KEPT ? nrio_transfer.backup_name : "",
             result==NRIO_FILE_OLD_KEPT ? " kept.\n" : "",
             leftover ? "NRIOUPD.TMP also remains.\n" : "");
    MessagePage("Update file saved",notice);
}

void DoCartBoot() {
    consoleClear();
    if (!wasDSi || !(REG_SCFG_EXT & BIT(15))) {
        DoError("Start nrioTool in DSi mode.", false);
        return;
    }
    puts("Loading XuluMenu...");
    nrioTool_unmount_setup_cart();
    nrio_recovery_shutdown();
    if (!nitroFSMounted || !launchBundledXuluMenu())
        DoError("Cannot verify XuluMenu.\nCheck sd:/nrioTool.nds.", false);
}

// Match the two-CPU startup sequence before handing off to stock XMenu.
static __attribute__((noinline)) const char *InitSlotForXMenuBoot() {
    if (!isDSiMode() || !SCFGUnlocked || !nrio_slot1_allowed())
        return "Need DSi SD and a present cart.";

    nrioTool_unmount_setup_cart();
    nrio_recovery_shutdown();

    disableSlot1();
    DoWait(25);
    if (!nrio_slot1_allowed()) return "Cart removed during reset.";
    enableSlot1();
    DoWait(15);
    if (!nrio_slot1_allowed()) return "Cart removed during reset.";

    while (fifoCheckValue32(NRIO_CARD_INIT_CHANNEL))
        fifoGetValue32(NRIO_CARD_INIT_CHANNEL);
    sysSetCardOwner(BUS_OWNER_ARM7);
    if (!fifoSendValue32(NRIO_CARD_INIT_CHANNEL, NRIO_CARD_INIT_REQUEST)) {
        sysSetCardOwner(BUS_OWNER_ARM9);
        return "Could not request ARM7 init.";
    }

    u32 status = UINT32_MAX;
    for (unsigned frame = 0; frame < 300; ++frame) {
        if (fifoCheckValue32(NRIO_CARD_INIT_CHANNEL)) {
            status = fifoGetValue32(NRIO_CARD_INIT_CHANNEL);
            break;
        }
        swiWaitForVBlank();
    }
    sysSetCardOwner(BUS_OWNER_ARM9);
    if (status == UINT32_MAX) return "ARM7 did not reply. Reboot.";
    if (!nrio_slot1_allowed()) return "Cart removed during ARM7 init.";
    if (status == NRIO_CARD_INIT_BAD_HEADER) return "ARM7 rejected the cart header.";
    if (status == NRIO_CARD_INIT_WRONG_OWNER) return "ARM7 did not own Slot-1.";
    if (status != NRIO_CARD_INIT_OK) return "ARM7 cart transfer failed.";

    // Skip a second power cycle after ARM7. Run the regular ARM9 and
    // NAND setup before the caller verifies the existing B7 map.
    if (CardInit(true) != 0) return "ARM7 passed, ARM9 init failed.";
    return nullptr;
}

static bool CanBootXMenu() {
    return wasDSi && SCFGUnlocked && sdMounted && rawNandAvailable &&
           nrio_slot1_allowed() && !nrio_cart_probe_is_foreign();
}

// Require a fresh press after the picker closes. Back wins a chord.
static bool CartMenuAccept() {
    constexpr unsigned buttons=KEY_A|KEY_B;
    bool released=false;
    for (;;) {
        swiWaitForVBlank();
        if (!nrio_slot1_allowed()) return false;
        scanKeys();
        if (!released) {
            released=!(keysHeld()&buttons);
            continue;
        }
        unsigned choice=keysDown()&buttons;
        if (choice) return choice==KEY_A;
    }
}

struct CartMenuScreen {
    CartMenuScreen() { TopDebugOverlayBegin(); }
    ~CartMenuScreen() { WorkspaceEnd(); TopDebugOverlayEnd(); }
};

// This path never calls an installer. The user must reopen nrioTool and
// select the operation again, including a new save check and confirmation.
static void DoBootXMenu(bool pending=false, bool stock=false) {
    uint32_t cluster=0, staged=0;
    {
        CartMenuScreen screen;
        const bool canBoot=CanBootXMenu();
        if (pending) diskview::pending(canBoot,stock);
        else diskview::boot();
        if (!CartMenuAccept() || !canBoot || !CanBootXMenu()) return;
        OperationPage(false,"Boot XMenu/XuluMenu","Verifying cart menu...","Please wait",nullptr);
        swiWaitForVBlank();
        const char *error = InitSlotForXMenuBoot();
        if (!error) error = nrioTool_prepare_xmenu_via_udisk(&cluster,&staged);
        if (!nrio_slot1_allowed()) return;
        if (error) {
            OperationPage(true,"Cart menu unavailable",error,"No firmware changes",nullptr);
            OperationPage(false,"Boot the N-Card normally",
                          pending ? "Wait for the save to finish.\nThen reopen nrioTool and\nreturn to XuluDisk Manager." :
                                    "Check the cart menu and map.\nFor bundled XuluMenu use\nUtility Menu > XuluMenu >\nOpen file browser.",
                          "A or B  Back",nullptr);
            CartMenuAccept();
            return;
        }
        OperationPage(false,"Boot XMenu/XuluMenu","Starting xmenu.dat...","Please wait",nullptr);
        do {
            swiWaitForVBlank();
            if (!nrio_slot1_allowed()) return;
            scanKeys();
        } while (keysHeld());
    }
    if (!nrio_slot1_allowed()) return;
    if (staged) {
        launchCartXuluMenu(staged);
        return;
    }
    SetSCFG();
    runLaunchEngine(-1, cluster, false);
    ErrorState = true;
}

static void DoGM9iBoot() {
    const char *filename="sd:/nrioFiles/GM9Nrio.nds";
    const char *partial="sd:/nrioFiles/GM9Nrio.nds.part";
    if (access(filename,F_OK)!=0 && errno==ENOENT && nitroFSMounted) {
        OperationPage(false,"GodMode9Nrio","Extracting the bundled tool\nto sd:/nrioFiles...","Please wait",nullptr);
        FILE *src=fopen("nitro:/GM9Nrio.z","rb");
        if (src) {
            int fd=open(partial,O_WRONLY|O_CREAT|O_EXCL,0666);
            FILE *dest=fd<0 ? nullptr : fdopen(fd,"wb");
            bool copied=dest && nrio_unpack_gm9(src,dest);
            if (fclose(src)) copied=false;
            if (dest) {
                if (fclose(dest)) copied=false;
            } else if (fd>=0) close(fd);
            if (!copied || access(filename,F_OK)==0 || errno!=ENOENT || rename(partial,filename)) {
                if (fd>=0) unlink(partial);
                MessagePage("Cannot extract GodMode9Nrio",
                            "Check free space and any\nGM9Nrio.nds.part in nrioFiles.\nYou can also copy the tool\nto sd:/nrioFiles/GM9Nrio.nds.");
                return;
            }
        }
    }
    struct stat st;
    if (stat(filename,&st) || !S_ISREG(st.st_mode) || st.st_size<512 || !st.st_ino) {
        MessagePage("GodMode9Nrio unavailable","Check the launcher and SD file\nsd:/nrioFiles/GM9Nrio.nds");
        return;
    }
    OperationPage(false,"GodMode9Nrio","Starting GM9Nrio.nds...","Please wait",nullptr);
    // Leave DSi storage available if extraction or file checks fail.
    SetSCFG();
    runLaunchEngine(-1,st.st_ino,true);
    ErrorState=true;
}


static void NandDumpError(const char *detail) {
    MessagePage("NAND dump stopped",detail);
}

enum class NandDumpMode { Quick, Full, UdiskMap };

struct NandDumpSession {
	FILE *file;
	u32 sectors;
	u32 progressInterval;
};

static bool NandDumpContinue(u32 done, void *context) {
	const auto &session = *static_cast<NandDumpSession *>(context);
	scanKeys();
	if (!nrio_slot1_allowed() || (keysDown() & KEY_B)) return false;
	if (done % session.progressInterval == 0) {
		char progress[80];
		snprintf(progress, sizeof(progress), "Copied\t%lu%%\n%lu / %lu sectors",
                 (unsigned long)((u64)done*100/session.sectors),
		         (unsigned long)done, (unsigned long)session.sectors);
		OperationPage(false,"Reading NAND",progress,"B  Cancel",nullptr);
	}
	return true;
}

static bool FullProgress(bool checking, uint32_t done, uint32_t total) {
    scanKeys();
    if (!nrio_slot1_allowed() || nrio_slot1_changed() || (keysDown()&KEY_B)) return false;
    if (done%4096==0) {
        char progress[112];
        snprintf(progress,sizeof progress,"Progress\t%lu%%\n%lu / %lu MiB\n%s",
                 (unsigned long)((u64)done*100/total),(unsigned long)(done/2048),
                 (unsigned long)((total+2047)/2048),
                 checking ? "Checking the saved prefix." : "B saves your progress.");
        OperationPage(false,checking?"Checking SD dump":"Reading NAND",progress,"B  Pause",nullptr);
    }
    return true;
}

static unsigned CartMenuChoice() {
    const unsigned buttons=KEY_A|KEY_B|KEY_X;
    bool released=false;
    for (;;) {
        swiWaitForVBlank();
        if (!nrio_slot1_allowed() || nrio_slot1_changed()) return KEY_B;
        scanKeys();
        if (!released) { released=!(keysHeld()&buttons); continue; }
        unsigned choice=keysDown()&buttons;
        if (choice) return choice;
    }
}

static void FullDumpUI(const nrio_raw_info &info,void *buffer) {
    const full_io io{
        [](uint32_t sector,uint32_t count,void *dst) {
            return nrio_slot1_allowed() && !nrio_slot1_changed() &&
                   nrio_recovery_read(sector,count,dst) && nrio_slot1_allowed();
        }, FullProgress
    };
    full_dump job{};
    char body[206];
    bool fresh=false;
    for (;;) {
        auto plan=full_plan(&job,"sd:/nrioFiles",info.nand_id,info.sectors,fresh,&io,buffer);
        if (plan!=FULL_OK) {
            NandDumpError(plan==FULL_READ ? "Cannot read cart samples.\nCheck Slot-1 and retry." :
                          "Cannot reserve a dump name.\nCheck sd:/nrioFiles.");
            return;
        }
        if (job.slot!=2) {
            snprintf(body,sizeof body,"%s.part\nSaved\t%lu / %lu MiB\nUse the same unchanged cart.\nX  Start a separate dump",
                     job.name,(unsigned long)(job.saved/2048),(unsigned long)(job.sectors/2048));
            OperationPage(false,"Resume NAND dump?",body,"A  Resume","B  Back");
            unsigned key=CartMenuChoice();
            if (key==KEY_X) { fresh=true; continue; }
            if (key!=KEY_A) return;
        } else {
            snprintf(body,sizeof body,"#Save in sd:/nrioFiles\n%s.bin\nSize\t%lu MiB\nMain data only. B pauses.\nEarlier files stay in place.",
                     job.name,(unsigned long)(job.sectors/2048));
            OperationPage(false,"Full NAND dump",body,"A  Save","B  Cancel");
            if (!CartMenuAccept() || nrio_slot1_changed()) return;
        }
        break;
    }
    struct statvfs space;
    if (statvfs("sd:/",&space) || (!space.f_frsize && !space.f_bsize)) {
        NandDumpError("Cannot check SD free space.\nCheck the SD and retry.");
        return;
    }
    const u64 unit=space.f_frsize ? space.f_frsize : space.f_bsize;
    const u64 need=(u64)job.sectors*512-job.existing+(job.slot==2 ? ((1024+unit-1)/unit)*unit : 0);
    if (unit*space.f_bavail<need) {
        snprintf(body,sizeof body,"Need %lu MiB free on SD.\nAvailable\t%lu MiB\nExisting dumps are unchanged.",
                 (unsigned long)((need+1048575)/1048576),(unsigned long)(unit*space.f_bavail/1048576));
        NandDumpError(body);
        return;
    }
    OperationPage(false,"Full NAND dump","Checking the cartridge...","Please wait",nullptr);
    auto result=full_run(&job,&io,buffer);
    if (result==FULL_OK) {
        snprintf(body,sizeof body,"#Saved in sd:/nrioFiles\n%s.bin\nSize\t%lu KiB",job.name,(unsigned long)(job.sectors/2));
        MessagePage("NAND dump complete",body);
        return;
    }
    const char *reason="Check SD and retry.";
    switch (result) {
        case FULL_PAUSED: reason="Progress saved."; break;
        case FULL_CHANGED: reason="Cart data changed."; break;
        case FULL_READ: reason="Cart read failed."; break;
        case FULL_WRITE: reason="SD write or size error."; break;
        case FULL_METADATA: reason="Checkpoint error."; break;
        case FULL_CORRUPT: reason="SD data mismatch. Use X\nfor a separate dump."; break;
        case FULL_RENAME: reason="Cannot rename the dump."; break;
        default: break;
    }
    if (!nrio_slot1_allowed() || nrio_slot1_changed()) reason="Cart removed or changed.";
    snprintf(body,sizeof body,"%s\n%s.part\n%lu / %lu sectors saved\n%s",reason,job.name,
             (unsigned long)job.saved,(unsigned long)job.sectors,
             job.slot==2 ? "Check the SD card." : "Keep .part and .rsm together.\nReopen Full NAND dump.");
    MessagePage(result==FULL_PAUSED?"NAND dump paused":"NAND dump stopped",body);
}

static __attribute__((noinline)) void DumpNand(NandDumpMode mode) {
	// Restore the art before returning to any menu, including on cancel.
	struct RestoreCanvas { ~RestoreCanvas() { WorkspaceEnd(); } } restoreCanvas;
	const bool full = mode == NandDumpMode::Full;
	const bool map = mode == NandDumpMode::UdiskMap;
	const bool sdOnly = full || map;
	if (!nrio_slot1_allowed()) return;
	if ((wasDSi && !sdMounted) || (!wasDSi && !fatMounted)) MountFATDevices(wasDSi);
	if (sdOnly && (!wasDSi || !sdMounted)) {
		NandDumpError("This dump needs DSi SD.");
		return;
	}
	if (!sdOnly && ((wasDSi && !sdMounted) || (!wasDSi && !fatMounted))) {
		NandDumpError(wasDSi ? "Could not mount the DSi SD." : "Could not mount storage.");
		return;
	}

	OperationPage(false,"Raw NAND dump","Checking the cart...","Please wait",nullptr);
	nrio_raw_info info;
	if (!nrio_srl_open(&info)) {
		NandDumpError("Could not probe Slot-1 NAND.");
		return;
	}
	const u32 firstSector = map ? NRIO_UDISK_MAP_START / NRIO_DUMP_SECTOR_BYTES : 0;
	const u32 sectors = map ? NRIO_UDISK_MAP_SIZE / NRIO_DUMP_SECTOR_BYTES :
	                    full ? info.sectors : NRIO_TEST_DUMP_SECTORS;
	if (info.sectors < firstSector || info.sectors - firstSector < sectors) {
		nrio_recovery_shutdown();
		NandDumpError("NAND smaller than dump range.");
		return;
	}

    const char *root=sdMounted ? "sd:/nrioFiles" : "fat:/nrioFiles";
    const char *stem=map ? "udisk-map" : "nrio_data";
    const u64 bytes=(u64)sectors*NRIO_DUMP_SECTOR_BYTES;
    if (bytes>UINT32_MAX) {
        nrio_recovery_shutdown();
        NandDumpError("Image exceeds the FAT file limit.\nUse a quick sample instead.");
        return;
    }
    if (full) {
        void *buffer=malloc(FULL_BUFFER);
        if (buffer) FullDumpUI(info,buffer);
        else NandDumpError("Not enough memory for dump.");
        free(buffer);
        nrio_recovery_shutdown();
        return;
    }
    if (sdMounted) {
        struct statvfs space;
        if (statvfs("sd:/",&space) ||
            (u64)(space.f_frsize ? space.f_frsize : space.f_bsize)*space.f_bavail < bytes) {
            nrio_recovery_shutdown();
            NandDumpError("Cannot confirm free SD space.\nCheck the card and retry.");
            return;
        }
    }
    // The original filenames remain the first choice on a fresh volume.
    // Skip both completed images and unfinished jobs without truncating either.
    char name[24], path[56], partial[56], body[160];
    bool available=false;
    for (unsigned slot=0;slot<1000;++slot) {
        if (slot) snprintf(name,sizeof name,"%s-%03u",stem,slot);
        else snprintf(name,sizeof name,"%s",stem);
        snprintf(path,sizeof path,"%s/%s.bin",root,name);
        snprintf(partial,sizeof partial,"%s/%s.part",root,name);
        if (access(path,F_OK)==0) continue;
        if (errno!=ENOENT) break;
        if (access(partial,F_OK)==0) continue;
        if (errno!=ENOENT) break;
        available=true;
        break;
    }
    if (!available) {
        nrio_recovery_shutdown();
        NandDumpError("Cannot reserve a dump name.\nCheck the nrioFiles folder.");
        return;
    }
    snprintf(body,sizeof body,"#Save in %s\n%s.bin\nSize\t%lu KiB\nMain data only.\nEarlier dumps stay in place.",
             root,name,(unsigned long)(bytes/1024));
    OperationPage(false,map?"Dump uDisk map":"Quick NAND sample",body,"A  Save","B  Cancel");
    if (!CartMenuAccept() || nrio_slot1_changed()) {
        nrio_recovery_shutdown();
        return;
    }
    constexpr u32 chunkSectors=32;
    alignas(4) static u8 buffer[chunkSectors*NRIO_DUMP_SECTOR_BYTES];
    int fd=open(partial,O_WRONLY|O_CREAT|O_EXCL,0666);
    FILE *dest=fd<0 ? nullptr : fdopen(fd,"wb");
    if (!dest) {
        if (fd>=0) { close(fd); unlink(partial); }
        nrio_recovery_shutdown();
        NandDumpError("Cannot create dump file.\nCheck storage and retry.");
        return;
    }
    NandDumpSession session{dest,sectors,128u};
	const nrio_dump_ops ops{
		NandDumpContinue,
		[](u32 lba, u32 count, void *data, void *) {
			return nrio_recovery_read(lba, count, data);
		},
		[](const void *data, u32 count, void *ctx) {
			auto &out = *static_cast<NandDumpSession *>(ctx);
			return nrio_slot1_allowed() &&
			       fwrite(data, NRIO_DUMP_SECTOR_BYTES, count, out.file) == count;
		},
		&session,
	};
	u32 done;
	// Keep the existing single-sector read/write cadence for a same-cart quick dump.
	const auto result = nrio_stream_nand_dump(firstSector, sectors, sdMounted ? chunkSectors : 1, buffer, &ops, &done);
    const bool closed=fclose(dest)==0;
    nrio_recovery_shutdown();
    struct stat st;
    const char *reason=nullptr;
    if (!nrio_slot1_allowed()) reason="Cart removed or changed.";
    else if (!closed || result==NRIO_DUMP_SAVE_FAILED) reason="Storage write failed.";
    else if (result==NRIO_DUMP_CANCELLED) reason="Dump cancelled.";
    else if (result!=NRIO_DUMP_OK) reason="Cart read failed.";
    else if (stat(partial,&st) || (u64)st.st_size!=bytes) reason="File size check failed.";
    else if (access(path,F_OK)==0 || errno!=ENOENT || rename(partial,path)) reason="Cannot rename the dump.";
    if (reason) {
        snprintf(body,sizeof body,"%s\n%lu / %lu sectors\n#Incomplete file\n%s.part\nEarlier dumps are unchanged.",
                 reason,(unsigned long)done,(unsigned long)sectors,name);
        MessagePage("NAND dump stopped",body);
    } else {
        snprintf(body,sizeof body,"#Saved in %s\n%s.bin\nSize\t%lu KiB",root,name,(unsigned long)(bytes/1024));
        MessagePage("NAND dump complete",body);
    }
}

static void RefreshSrlLayout() {
	nrio_raw_info info;
	rawNandAvailable = nrio_slot1_allowed() && nrio_srl_open(&info);
	srlLayout = rawNandAvailable ? nrio_srl_detect(info.sectors) : nrio_srl_layout{};
	nrio_recovery_shutdown();
}

// Only startup waits here. Later ejections leave the menus available.
static bool WaitForStartupCart(bool &recover) {
	if (nrio_slot1_allowed()) return true;

	consoleClear();
	puts("No cart inserted.\n");
	puts("Insert a cart for normal use.");
	const bool canRecover = wasDSi && SCFGUnlocked && sdMounted;
	if (canRecover) puts("For an unbootable cart, leave\nSlot-1 empty and press Y.");
	nrio_button_legend("B Continue without cart", canRecover ? "Y Recover unbootable cart" : nullptr);
	for (;;) {
		swiWaitForVBlank();
		scanKeys();
		const u32 keys = keysDown();
		if (canRecover && (keys & KEY_Y)) {
			recover = true;
			return false;
		}
		bool inserted;
		if (nrio_slot1_take_change(&inserted) && inserted && nrio_slot1_allowed()) return true;
		if (keys & KEY_B) return false;
	}
}

static void ForgetCartState() {
	nrio_reads = {};
	nrio_recovery_shutdown();
	rawNandAvailable = false;
	srlLayout = nrio_srl_layout{};
	nrio_forget_rom_probe();
	nrio_cart_probe_forget();
}

static void ServiceSlot1Change() {
	bool inserted;
	if (!nrio_slot1_changed()) return;
	// Leave the latch set until after the old mount has been discarded.
	nrioTool_unmount_setup_cart();
	if (!nrio_slot1_take_change(&inserted)) return;
	ForgetCartState();
	if (inserted && nrio_slot1_allowed()) {
		const u32 status = CardInit();
		if (nrio_slot1_allowed()) RefreshSrlLayout();
		WarningPosted = status || !rawNandAvailable;
		LoadTopScreen(WarningPosted);
		consoleClearTop(false);
		if (nrio_cart_probe_is_foreign()) PrintToTop("This is not an N-Card.\n", -1, false);
		else if (!rawNandAvailable) PrintToTop("New cart: NAND not ready.\n", -1, false);
		else if (status) PrintToTop("New cart: raw NAND available.\n", -1, false);
	} else {
		WarningPosted = true;
		LoadTopScreen(true);
		PrintToTop("Cart removed.\nInsert another N-Card.\n", -1, true);
	}
}

static void DoNandDump(const char *name, u32 address, u32 directSectors = 0, bool padBanner = false) {
	static u32 addresses[NRIO_SRL_MAP_ENTRIES];
	alignas(4) static u8 buffer[NRIO_SRL_MAP_BLOCK];

    struct Restore { ~Restore() { WorkspaceEnd(); } } restore;
    char body[128];
    snprintf(body,sizeof body,"Save a copy in nrioFiles?\n#File\n%s",name);
    OperationPage(false,"Dump cart data",body,"A  Save","B  Cancel");
    if (!CartMenuAccept() || nrio_slot1_changed()) return;

	const char *root = wasDSi ? "sd:/nrioFiles" : "fat:/nrioFiles";
	char path[56], temporary[56], outputName[32];
	const bool numbered = !strcmp(name, "safe-original.nds");
	bool available = false;
	for (unsigned i = 0; i <= (numbered ? 999u : 0u); ++i) {
		if (i == 0) snprintf(outputName, sizeof(outputName), "%s", name);
		else snprintf(outputName, sizeof(outputName), "safe-original-%03u.nds", i);
		snprintf(path, sizeof(path), "%s/%s", root, outputName);
		snprintf(temporary, sizeof(temporary), "%s/%s.part", root, outputName);
		if (access(path, F_OK) != 0 && errno == ENOENT &&
            access(temporary, F_OK) != 0 && errno == ENOENT) {
			available = true;
			break;
		}
	}
	if (!available) {
		DoError(numbered ? "No free safe-mode dump name." :
		        "Move the existing dump or .part\nfile before dumping again.", false);
		return;
	}

	nrio_raw_info info;
	if (!nrio_srl_open(&info)) {
		DoError("Could not probe Slot-1 NAND.", false);
		return;
	}
	u32 blocks = 1;
	if (!directSectors && !nrio_srl_plan(address, info.sectors, addresses, &blocks)) {
		nrio_recovery_shutdown();
		DoError("Invalid or unreadable SRL map.", false);
		return;
	}

    int fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL,0666);
    FILE *dest=fd<0 ? nullptr : fdopen(fd,"wb");
    if (!dest) {
        if (fd>=0) { close(fd); unlink(temporary); }
		nrio_recovery_shutdown();
		DoError("Could not create the dump file.", false);
		return;
	}
	const u32 sectors = directSectors ? directSectors : NRIO_SRL_MAP_BLOCK / SECTOR_SIZE;
	bool ok = true;
	bool cancelled = false;
	for (u32 i = 0; i < blocks; ++i) {
		scanKeys();
        if (!nrio_slot1_allowed() || (keysDown() & KEY_B)) {
            cancelled=true;
            break;
        }
        if (i%32==0 || i+1==blocks) {
            snprintf(body,sizeof body,"%s\nBlock %lu of %lu",outputName,(unsigned long)i+1,(unsigned long)blocks);
            OperationPage(false,"Dumping cart data",body,"B  Cancel",nullptr);
        }
		const u32 blockAddress = directSectors ? address : addresses[i];
		const size_t bytes = sectors * SECTOR_SIZE;
		ok = nrio_recovery_read(blockAddress / SECTOR_SIZE, sectors, buffer) &&
		     fwrite(buffer, 1, bytes, dest) == bytes;
		if (!ok) break;
	}

	if (ok && !cancelled && padBanner) {
		const u8 padding[0x40] = {};
		ok = fwrite(padding, 1, sizeof(padding), dest) == sizeof(padding);
	}
	if (fclose(dest)) ok = false;
	nrio_recovery_shutdown();
    if (!ok || cancelled || !nrio_slot1_allowed()) {
        const char *reason=!nrio_slot1_allowed() ? "Cart removed or changed." :
                           cancelled ? "Dump cancelled." : "Could not read or save data.";
        snprintf(body,sizeof body,"%s\n%s",reason,remove(temporary) ? "Check the .part file." : "Partial file removed.");
        MessagePage("Dump stopped",body);
        return;
    }
    if (access(path,F_OK)==0 || errno!=ENOENT || rename(temporary,path)) {
        MessagePage("Cannot finish dump","Keep the .part file and\ncheck the nrioFiles folder.");
        return;
    }
    snprintf(body,sizeof body,"Saved to nrioFiles\n%s",outputName);
    MessagePage("Dump complete",body);
}

#include "recovery/recovery-ui.h"
extern "C" void nrioTool_export_recovery(const char *root);
extern "C" void nrioTool_export_support(const char *root);
extern "C" bool nrioTool_c1_read_test(const char *root);
#include "udisk/menu/format-origin.h"
#include "dldi-menu/sector-zero.h"

static const char *RecoveryStorageRoot() {
	if (wasDSi) return sdMounted ? "sd:/nrioFiles" : nullptr;
	return fatMounted && GetSlot2Storage() ? "fat:/nrioFiles" : nullptr;
}

static void DoStorageRecovery(int action) {
	if (const char *root = RecoveryStorageRoot()) {
		nrioTool_sd_recovery(action, root);
		CardInit();
	}
}

static bool UsbMountAvailable() {
	return !wasDSi && usb_mount_bin && usb_mount_bin_end && nrio_slot2_usb_present();
}

static void DoUsbMount() {
	if (!UsbMountAvailable()) {
		DoError("Insert the N-Card USB writer\nin Slot-2 to mount.", false);
		return;
	}
	u32 size = (uintptr_t)usb_mount_bin_end - (uintptr_t)usb_mount_bin;
	runLaunchEngineFromMemory(usb_mount_bin, size);
	DoError("Could not start USB FAT mount.");
}

static void PrintColdDiagnostic(const char *line) {
	SelectTopConsole();
	puts(line);
	SelectBotConsole();
}

static void EndColdDiagnostics() {
	consoleClearTop(false);
	LoadTopScreen(WarningPosted);
}

static void DrawColdStatus(const char *status, const char *note, const char *controls) {
    char body[192];
    snprintf(body,sizeof body,"%s\n%s",status,note);
    OperationPage(false,"Recover unbootable cart",body,controls,nullptr);
}

static void RunColdRecovery() {
	// Consume insertion here rather than through ServiceSlot1Change, which
	// runs the normal ROM handshake before trying any NAND commands.
	nrioTool_unmount_setup_cart();
	ForgetCartState();
	LoadTopScreen(true);
	SelectBotConsole();
	enum class Prompt { Remove, Insert, Ready, None };
	Prompt shown = Prompt::None;
	bool sawEmpty = false;
	for (;;) {
		bool inserted = false;
		nrio_slot1_take_change(&inserted);
		if (!inserted) sawEmpty = true;
		const auto prompt = !inserted ? Prompt::Insert : sawEmpty ? Prompt::Ready : Prompt::Remove;
		const bool readyWasShown = shown == Prompt::Ready;
		if (shown != prompt) {
			shown = prompt;
			consoleClearTop(false);
			PrintColdDiagnostic("Cold NAND recovery");
			PrintColdDiagnostic(inserted ? "Slot-1: cart detected" : "Slot-1: empty");
			PrintColdDiagnostic("NAND probe not started.");
            const char *body=prompt==Prompt::Remove ?
                "!Remove the cart\nRecovery starts with an\nempty Slot-1." :
                prompt==Prompt::Insert ?
                "#Slot-1 is empty\nInsert the N-Card you\nwant to recover." :
                "#Cart detected\nPress A to check the NAND.";
            DrawColdStatus(body,"This check does not write.",
                           prompt==Prompt::Ready?"A Check NAND   B Back":"B Back");
		}
		swiWaitForVBlank();
		scanKeys();
		const u32 keys = keysDown();
		if (keys & KEY_B) { WorkspaceEnd(); EndColdDiagnostics(); return; }
		if (readyWasShown && prompt == Prompt::Ready && nrio_slot1_allowed() && (keys & KEY_A)) break;
	}

	if (access("sd:/nrioFiles", F_OK) != 0) mkdir("sd:/nrioFiles", 0777);
	FILE *file = fopen("sd:/nrioFiles/COLD-NAND.TXT", "a");
	const nrio_cold_report report{file, PrintColdDiagnostic};
	consoleClearTop(false);
	DrawColdStatus("Checking NAND...", "See details on top.", "");
	enableSlot1();
	DoWait(15);
	struct nrio_cold_session session;
	const bool verified = nrio_cold_recovery_check(&report, &session);
	bool restoreOpened = false;
	if (verified) {
		DrawColdStatus("NAND access verified.", "No NAND writes made.", "A Restore from SD   B Back");
		for (;;) {
			swiWaitForVBlank();
			if (nrio_slot1_changed()) break;
			scanKeys();
			const u32 keys = keysDown();
			if (keys & KEY_B) break;
			if (keys & KEY_A) {
				WorkspaceEnd();
				restoreOpened = true;
				nrio_cold_restore_block0("sd:/nrioFiles", &session, &report);
				break;
			}
		}
	}
	nrio_recovery_shutdown();
	bool saved = false;
	if (file) {
		saved = !ferror(file);
		if (fclose(file) != 0) saved = false;
	}
	const char *log = saved ? "Saved COLD-NAND.TXT to SD." : "Could not save log to SD.";
	if (restoreOpened) {
		printf("\n%s\n\n", log);
		nrio_button_legend("A/B Back", nullptr);
	} else {
		DrawColdStatus(verified ? "No restore performed." : "NAND access not verified.",
		               log, "A/B Back");
	}
	do { swiWaitForVBlank(); scanKeys(); }
	while (!nrio_slot1_changed() && !(keysDown() & (KEY_A | KEY_B)));
	WorkspaceEnd();
	EndColdDiagnostics();
}

extern "C" void nrio_snapshot_menu(void);
extern "C" void nrio_raw_sram_menu(void);
extern "C" void nrio_retention_menu(void);
extern "C" void nrio_bank_menu(void);
void RunXuluSettings();
bool InstallXuluMenu();
void RestoreStockMenu();
void XuluStatus();
void RunCartChecks();
void ReviewB7();

enum class MenuAction {
	Back, CartChanged, MenuGroup, SaveGroup, CheckGroup, RecoveryGroup, ToolsGroup,
	Utility, Dldi, FileBrowser,
	DumpMain, DumpStage2, DumpUdisk, DumpFireline, DumpBanner, DumpCartRom, Dumps, QuickNandDump, FullNandDump, UdiskMapDump,
	BootCart, BatchChecks, ReviewB7, XuluStatus, InstallFileMenu, RestoreStockMenu, BankSetup, SaveSnapshot, RawSram, Retention, XuluSettings, BootXMenu, CompareXMenuMap, BootGm9, Usb, Diagnostics,
	CheckCart, ColdRecovery, ExportRecovery, ExportSupport, CompareC1, SaveBlock0, Advanced, BuildUpdate,
	PatchSafeMode, PatchMainMarker, BypassSafeMode, InstallBanner, RestoreArm7, RestoreBlock0, ForceBlock0, RepairBootPadding, ReplaceSafeMode, ConvertDirectBoot, PreviewConversion, UndoConversion, RepairUdisk, UdiskSetup, QuickFormat, FullFormat, Cluster64, Cluster32, Cluster16,
	ContinueSetup, ManualSetup, ManualDisk, FatCheck, DiskManager, DiskReview, DiskInstall, InstallUdisk, InstallCustomUdisk, SetupStockMenu, CopyXMenu, RemoveUpdater,
	DumpFatSector, RestoreFatSector, DumpFatImage, FormatHelp,
};

struct MenuItem {
	MenuAction action;
	const char *label;
	bool available = true;
};

static MenuAction PickVisible(const char *title, const MenuItem *const *visible,
                              unsigned count, bool exits) {
	picker::Layout menu{count,0,0};
	MenuAction result=MenuAction::Back;
	bool redraw=true;
	while (true) {
		if (redraw) {
			menu.reveal();
			const char *names[picker::rows]={};
			for (unsigned i=0;i<picker::rows && menu.first+i<count;++i)
				names[i]=visible[menu.first+i]->label;
			DrawPicker(title,names,count,menu.first,menu.selected,exits);
			redraw=false;
		}
		swiWaitForVBlank();
		if (nrio_slot1_changed()) { result=MenuAction::CartChanged; break; }
		scanKeys();
		const u32 keys=keysDown();
		if (keys & KEY_B) break;
		if (!count) continue;
		const unsigned previous=menu.selected;
		if (keys & KEY_UP) menu.selected=previous?previous-1:count-1;
		else if (keys & KEY_DOWN) menu.selected=(previous+1)%count;
		else if (keys & (KEY_LEFT|KEY_RIGHT)) menu.page(keys & KEY_RIGHT);
		else if (keys & KEY_A) {
			result=visible[menu.selected]->action;
			break;
		} else if (keys & KEY_TOUCH) {
			touchPosition tap;
			touchRead(&tap);
			if (tap.py>=170 && tap.px<116 && count>picker::rows) {
				menu.page(tap.px>=58);
			} else {
				const unsigned hit=menu.hit(tap.px,tap.py);
				if (hit==picker::none) continue;
				if (hit==previous) { result=visible[hit]->action; break; }
				menu.selected=hit;
			}
		}
		if (menu.selected!=previous) {
			nrioMenuClick();
			redraw=true;
		}
	}
	WorkspaceEnd();
	return result;
}

template <size_t count>
static MenuAction PickAction(const char *title, const MenuItem (&items)[count], bool exits = false) {
	const MenuItem *visible[count];
	unsigned total=0;
	for (const auto &item : items)
		if (item.available) visible[total++]=&item;
	return PickVisible(title,visible,total,exits);
}

static void RunRecoveryAction(int action, const char *startupRecoveryRoot) {
	if (startupRecoveryRoot) nrioTool_sd_recovery(action, startupRecoveryRoot);
	else DoStorageRecovery(action);
}


static bool CanFormatCart() {
	return nrio_can_format(launchPath, wasDSi, sdMounted,
	                       !wasDSi && GetSlot2Storage(), fatMounted);
}

static bool MainInstallMenu();

template <size_t N>
static MenuAction SetupChoice(const char *title, const char *body, const MenuItem (&items)[N]) {
    CartMenuScreen screen;
    OperationPage(true,"Guided Setup",body,"B   Exit setup",nullptr);
    return PickAction(title,items);
}

extern "C" bool nrio_fat_save_idle(void) {
    return wasDSi && sdMounted && nrio_slot1_allowed() && !nrio_slot1_changed() &&
           !nrio_cart_probe_is_foreign() && CheckDiskSave()==DiskSave::Idle;
}

static bool SetupCartPresent() {
    return wasDSi && sdMounted && nrio_slot1_allowed() &&
           !nrio_slot1_changed() && !nrio_cart_probe_is_foreign();
}

// Read-only detection is advisory. Never carry a format recommendation
// through a backup, firmware change or media change without checking again.
static __attribute__((noinline)) nrio_setup_target SetupTarget() {
    if (!SetupCartPresent()) return NRIO_SETUP_UNKNOWN;
    CartMenuScreen screen;
    OperationPage(false,"Guided Setup","Checking firmware and FAT...","Please wait",nullptr);
    nrio_fat_check check{};
    const auto fs=nrioTool_check_report_filesystem(&check);
    if (check.read_errors || check.rejected) return NRIO_SETUP_UNKNOWN;
    if (fs==NRIO_CART_FS_READY && nrioTool_mount_report_cart()) {
        nrioTool_unmount_setup_cart();
        return NRIO_SETUP_MOUNTED;
    }
    if (fs!=NRIO_CART_FS_NO_MAP || check.markers) return NRIO_SETUP_UNKNOWN;
    nrio_raw_info info{};
    if (!nrio_open_cart_view(NRIO_RAW_MAIN_READ,&info)) return NRIO_SETUP_UNKNOWN;
    const auto result=nrio_setup_target_for(&info);
    nrio_recovery_shutdown();
    return SetupCartPresent() ? result : NRIO_SETUP_UNKNOWN;
}

// A skipped save stays pending. Only the current setup step may proceed,
// and only while the same cart and pending save type are still present.
static bool ConfirmSkipSave(DiskSave expected) {
    if (!SetupCartPresent()) return false;
    OperationPage(false,"Continue without saving?",
                  "!Progress may be lost.\n"
                  "The save will stay pending.\n"
                  "Keep any SD backup. Do not\n"
                  "start another game until\n"
                  "you recover this save.",
                  "A  Continue","B  Back");
    if (!CartMenuAccept() || !SetupCartPresent()) return false;
    if (CheckDiskSave()!=expected) {
        if (SetupCartPresent()) DoError("Save status changed.\nRun Check Cart again.",false);
        return false;
    }
    return SetupCartPresent();
}

static bool SaveFailureChoice(DiskSave state,const char *title,const char *detail) {
    if (!SetupCartPresent()) return false;
    OperationPage(false,title,detail,"X  Skip save","B  Back");
    return CartMenuChoice()==KEY_X && ConfirmSkipSave(state);
}

static bool SetupSaveReady(DiskSave &state) {
    if (state==DiskSave::Idle) return true;
    CartMenuScreen screen;
    if (state!=DiskSave::Pending && state!=DiskSave::Banked) {
        diskview::blocked(state);
        CartMenuAccept();
        return false;
    }
    char folder[48]={}, owner[256]={}, body[224];
    OperationPage(true,"Pending game save","Reading the save twice.\nBacking up files to SD.",
                  "Keep power connected",nullptr);
    OperationPage(false,"Guided Setup","Game maps remain unchanged.","Please wait",nullptr);
    if (!nrio_review_pending(state==DiskSave::Banked,folder,owner)) {
        return SaveFailureChoice(state,"Save backup failed",
            "Could not verify the save.\nNo cart changes. Check SD\nspace or try Save snapshot.\n"
            "!X continues without saving.");
    }
    if (!SetupCartPresent()) return false;
    const char *name=strrchr(owner,'/');
    name=name ? name+1 : owner;
    snprintf(body,sizeof body,"#Pending save\n%.29s\n%s\n#Verified SD backup\n%s",
             name,state==DiskSave::Banked ? "Banked save" : "Standard save",folder);
    OperationPage(true,"Save snapshot",body,"Keep the backup",nullptr);
    OperationPage(false,"Finish pending save",
                  "Write back and verify the\nsave before clearing its\npending record.\n"
                  "#X  Continue without saving",
                  "A  Finish save","B  Cancel");
    const unsigned key=CartMenuChoice();
    if (key==KEY_X) return ConfirmSkipSave(state);
    if (key!=KEY_A || !SetupCartPresent()) return false;
    OperationPage(false,"Finishing save","Checking files and save data.\nPlease wait.","Keep power connected",nullptr);
    if (!nrio_finish_reviewed() || !SetupCartPresent() || CheckDiskSave()!=DiskSave::Idle) {
        return SaveFailureChoice(state,"Save not verified",
            "Keep the SD backup and cart\nfiles. No game maps changed.\n"
            "!X continues without saving.");
    }
    state=DiskSave::Idle;
    return SetupCartPresent();
}

static void SetupMenuAndRestore(const char *root, bool ask=true) {
    if (!SetupCartPresent()) return;
    const MenuItem items[]={
        {MenuAction::InstallFileMenu,"Install XuluMenu"},
        {MenuAction::Back,"Exit setup"},
    };
    OperationPage(false,"Game launch setup","Checking game map space...","Please wait",nullptr);
    auto maps=nrio_game_maps(nullptr);
    if (!SetupCartPresent()) return;
    if (maps==NRIO_MAP_LEGACY) {
        const MenuItem repair[]={
            {MenuAction::ContinueSetup,"Prepare game maps"},
            {MenuAction::Back,"Exit setup"},
        };
        if (SetupChoice("Game launch setup",guided::mapText,repair)!=MenuAction::ContinueSetup) return;
    }
    if (!SetupCartPresent()) return;
    DiskSave state=CheckDiskSave();
    if (!SetupCartPresent()) return;
    if (!SetupSaveReady(state)) return;
    if (maps==NRIO_MAP_LEGACY) {
        OperationPage(false,"Game launch setup","Checking boot maps and\nbacking up old data to SD...","Keep power connected",nullptr);
        maps=nrio_game_maps(root);
        if (!SetupCartPresent() || maps==NRIO_MAP_CANCEL) return;
        if (maps==NRIO_MAP_READY && CheckDiskSave()!=state) {
            DoError("Check saves before setup.\nRun Check Cart again.",false);
            return;
        }
    }
    if (!SetupCartPresent()) return;
    if (maps==NRIO_MAP_UNKNOWN) {
        const MenuItem fallback[]={
            {MenuAction::Back,"Keep files / exit"},
            {MenuAction::InstallFileMenu,"Menu files only"},
        };
        if (SetupChoice("Check game maps","!Game maps unverified\nKeep backups. Do not format.\nMenu files can be installed.\nGame launch may still fail.",fallback)==MenuAction::InstallFileMenu &&
            SetupCartPresent()) MainInstallMenu();
        return;
    }
    if (maps!=NRIO_MAP_READY) {
        DoError("Game maps not verified.\nKeep backups. Do not format.\nRun Check Cart again.",false);
        return;
    }
    if (!ask || !nrio_current_menu()) {
        if (ask && SetupChoice("Menu files",guided::installText,items)!=MenuAction::InstallFileMenu) return;
        if (!SetupCartPresent() || !MainInstallMenu() || !SetupCartPresent()) return;
    }
    const MenuItem restore[]={
        {MenuAction::FileBrowser,"Restore with File Browser"},
        {MenuAction::Back,"Finish setup"},
    };
    const bool deferred=state!=DiskSave::Idle;
    if (SetupChoice(deferred?"Save still pending":"Setup complete",
                    deferred?guided::deferredText:guided::restoreText,restore)==MenuAction::FileBrowser &&
        SetupCartPresent()) nrio_file_browser(true,false,false);
}

static void RunAdvancedMenu(const char *root);
static void RunUdiskSetupMenu(const char *root);
static void RunDiskManager(const char *root);

// This explicit review is separate from the automatic update path. An
// unfamiliar firmware version never silently opts into replacement.
static bool ManualDiskInstall(const char *root) {
    if (!SetupCartPresent()) return false;
    DiskSave state=CheckDiskSave();
    if (!SetupCartPresent()) return false;
    if (state!=DiskSave::NoMap && !SetupSaveReady(state)) return false;
    nrio_disk_review review{};
    const bool missing=state==DiskSave::NoMap;
    if (nrio_manual_disk(root,&review,true,missing)!=NRIO_FOLLOWUP_REVIEWED ||
        !SetupCartPresent()) return false;
    const MenuItem choices[]={
        {MenuAction::DiskInstall,"Prepare XuluDisk install"},
        {MenuAction::Back,"Cancel"},
    };
    if (SetupChoice("Manual review",guided::manualDiskText,choices)!=MenuAction::DiskInstall ||
        !SetupCartPresent()) return false;
    if (CheckDiskSave()!=state || !SetupCartPresent()) {
        if (SetupCartPresent()) DoError("Save status changed.\nReview again. No writes.",false);
        return false;
    }
    return nrio_manual_disk(root,&review,false,missing)==NRIO_FOLLOWUP_VERIFIED;
}

static __attribute__((noinline)) bool ManualSetup(const char *root) {
    const MenuItem choices[]={
        {MenuAction::Advanced,"Advanced NAND tools"},
        {MenuAction::ColdRecovery,"Recover unbootable cart",SCFGUnlocked},
        {MenuAction::DiskManager,"XuluDisk Manager"},
        {MenuAction::ManualDisk,"Manual XuluDisk review"},
        {MenuAction::UdiskSetup,"uDisk setup / format"},
        {MenuAction::InstallFileMenu,"Install XuluMenu"},
        {MenuAction::FileBrowser,"Restore with File Browser"},
        {MenuAction::CheckCart,"Recheck cart"},
        {MenuAction::Back,"Exit setup"},
    };
    while (SetupCartPresent() && !ErrorState) {
        const auto action=SetupChoice("Manual setup",guided::manualText,choices);
        if (!SetupCartPresent()) return false;
        switch (action) {
            case MenuAction::Advanced: RunAdvancedMenu(root); break;
            case MenuAction::ColdRecovery: RunColdRecovery(); break;
            case MenuAction::DiskManager: RunDiskManager(root); break;
            case MenuAction::ManualDisk:
                if (ManualDiskInstall(root)) return true;
                break;
            case MenuAction::UdiskSetup: RunUdiskSetupMenu(root); break;
            case MenuAction::InstallFileMenu: SetupMenuAndRestore(root,false); break;
            case MenuAction::FileBrowser: nrio_file_browser(true,false,false); break;
            case MenuAction::CheckCart: return true;
            default: return false;
        }
    }
    return false;
}

static __attribute__((noinline)) bool RunSetupGuide(const char *root, nrio_recovery_followup step) {
    if (!root || strncmp(root,"sd:/",4) || !SetupCartPresent()) return false;
    auto target=step==NRIO_FOLLOWUP_GUIDE ? SetupTarget() : NRIO_SETUP_UNKNOWN;
    const bool mounted=step==NRIO_FOLLOWUP_READY;
    const bool manual=step==NRIO_FOLLOWUP_MANUAL || target==NRIO_SETUP_MOUNTED;
    const bool automatic=!manual && (mounted || target!=NRIO_SETUP_UNKNOWN);
    const MenuItem backups[]={
        {MenuAction::FileBrowser,"Copy files to SD"},
        {MenuAction::SaveSnapshot,"Save snapshot"},
        {MenuAction::ExportRecovery,"Export recovery bundle"},
        {MenuAction::FullNandDump,"Full NAND dump to SD"},
        {MenuAction::ContinueSetup,"Continue after backup",automatic},
        {MenuAction::ManualSetup,"Manual setup / recovery"},
        {MenuAction::FatCheck,"Check filesystem"},
        {MenuAction::Back,"Exit setup"},
    };
    for (;;) {
        if (!SetupCartPresent()) return false;
        const auto action=SetupChoice("Back up first",guided::backupText(target,mounted,manual),backups);
        if (!SetupCartPresent()) return false;
        if (action==MenuAction::FatCheck) { nrio_fat_screen(); return true; }
        if (action==MenuAction::ManualSetup) return ManualSetup(root);
        if (action==MenuAction::ContinueSetup && automatic) break;
        switch (action) {
            case MenuAction::FileBrowser: nrio_backup_browser(); break;
            case MenuAction::SaveSnapshot: nrio_snapshot_menu(); break;
            case MenuAction::FullNandDump: DumpNand(NandDumpMode::Full); break;
            case MenuAction::ExportRecovery:
                LoadTopScreen(true);
                SelectBotConsole();
                nrioTool_export_recovery(root);
                LoadTopScreen(WarningPosted);
                break;
            default: return false;
        }
    }
    if (mounted) { SetupMenuAndRestore(root); return false; }

    while (SetupCartPresent()) {
        const MenuItem actions[]={
            {MenuAction::PatchSafeMode,"Review DSi safe-mode patch",target==NRIO_SETUP_PATCH},
            {MenuAction::DiskReview,"Review XuluDisk",target==NRIO_SETUP_LINKER},
            {MenuAction::InstallUdisk,"Review stock uDisk 1.45",target==NRIO_SETUP_STOCK},
            {MenuAction::QuickFormat,"Review Quick Format",target==NRIO_SETUP_FORMAT},
            {MenuAction::Back,"Exit setup"},
        };
        auto action=SetupChoice("Guided Setup",guided::stepText(target),actions);
        if (action==MenuAction::Back || !SetupCartPresent()) return false;
        if (SetupTarget()!=target) break;
        if (action==MenuAction::QuickFormat) {
            if (!CanFormatCart()) break;
            if (nrioTool_quick_format(root)) SetupMenuAndRestore(root);
            return false;
        }
        int code;
        if (action==MenuAction::DiskReview) {
            if (nrio_guided_recovery(NRIO_DISK_REVIEW,root)!=NRIO_FOLLOWUP_REVIEWED ||
                !SetupCartPresent()) return false;
            const MenuItem install[]={
                {MenuAction::DiskInstall,"Install XuluDisk"},
                {MenuAction::Back,"Exit without installing"},
            };
            if (SetupChoice("Firmware",guided::stepText(target),install)!=MenuAction::DiskInstall ||
                !SetupCartPresent()) return false;
            if (SetupTarget()!=target) break;
            code=NRIO_DISK_LINKER;
        } else if (action==MenuAction::PatchSafeMode) code=0;
        else if (action==MenuAction::InstallUdisk) code=8;
        else return false;
        if (nrio_guided_recovery(code,root)!=NRIO_FOLLOWUP_VERIFIED || !SetupCartPresent()) return false;
        const auto next=SetupTarget();
        if (next==NRIO_SETUP_MOUNTED) { SetupMenuAndRestore(root); return false; }
        if (next==NRIO_SETUP_UNKNOWN || next==target ||
            (target!=NRIO_SETUP_PATCH && next!=NRIO_SETUP_FORMAT)) break;
        target=next;
    }
    if (SetupCartPresent()) DoError("Layout changed or unsupported.\nRun Check Cart again.\nDo not format to test it.",false);
    return false;
}

static void OfferMenuFiles(const char *root) {
	const MenuItem items[] = {
        {MenuAction::InstallFileMenu,"XuluMenu and restore files",wasDSi && sdMounted && nitroFSMounted},
		{MenuAction::SetupStockMenu, "Set up stock XMenu"},
		{MenuAction::Back, "Keep files / exit"},
	};
    if (nrio_slot1_changed()) return;
    const auto action=PickAction("Menu files",items);
    if (action==MenuAction::InstallFileMenu) SetupMenuAndRestore(root,false);
    else if (action==MenuAction::SetupStockMenu)
        nrioTool_udisk_setup(NRIO_UDISK_STOCK_MENU,root);
}

static void RunGuidedSetup(const char *root, nrio_recovery_followup step) {
	while (root && step != NRIO_FOLLOWUP_NONE && !nrio_slot1_changed()) {
		switch (step) {
			case NRIO_FOLLOWUP_GUIDE:
            case NRIO_FOLLOWUP_READY:
            case NRIO_FOLLOWUP_MANUAL:
                // Re-enter through Check Cart after manual installation or
                // an explicit recheck, without recursive menu calls.
                step=RunSetupGuide(root,step) && SetupCartPresent()
                     ? nrioTool_sd_recovery(5,root) : NRIO_FOLLOWUP_NONE;
                break;
            case NRIO_FOLLOWUP_PADDING: {
				const MenuItem items[] = {
					{MenuAction::RepairBootPadding, "Review padding repair"},
					{MenuAction::Back, "Exit without writing"},
				};
				if (PickAction("Boot padding", items) == MenuAction::RepairBootPadding)
					nrioTool_sd_recovery(15, root);
				return;
			}
			case NRIO_FOLLOWUP_CONVERT: {
				const MenuItem items[] = {
					{MenuAction::ConvertDirectBoot, "Review cart conversion"},
					{MenuAction::Back, "Exit without writing"},
				};
				if (PickAction("Direct-boot cart", items) != MenuAction::ConvertDirectBoot ||
				    nrio_slot1_changed() || nrio_cart_probe_is_foreign() ||
				    nrio_guided_recovery(16, root) != NRIO_FOLLOWUP_REVIEWED ||
				    nrio_slot1_changed() || nrio_cart_probe_is_foreign()) return;
				// Recheck the live cart and back up affected blocks before confirmation.
				step = nrioTool_sd_recovery(14, root);
				break;
			}
			case NRIO_FOLLOWUP_FINALIZE: {
				nrio_fat_check check{};
				const auto fs = nrioTool_check_report_filesystem(&check);
				if (fs == NRIO_CART_FS_READY) {
					const MenuItem items[] = {
						{MenuAction::Back, "Keep the existing files"},
						{MenuAction::InstallFileMenu, "XuluMenu and restore files", wasDSi && sdMounted && nitroFSMounted},
						{MenuAction::SetupStockMenu, "Review stock XMenu setup"},
					};
					const auto choice = PickAction("FAT map found", items);
					if (choice == MenuAction::InstallFileMenu) SetupMenuAndRestore(root, false);
					else if (choice == MenuAction::SetupStockMenu)
						nrioTool_udisk_setup(NRIO_UDISK_STOCK_MENU, root);
					return;
				}
				if (fs == NRIO_CART_FS_NO_MAP && !check.markers && !check.read_errors && !check.rejected) {
					step = NRIO_FOLLOWUP_FORMAT;
					break;
				}
				DoError("NAND map could not be verified.\n"
				        "Files have not been changed.\nSee Check Cart before formatting.", false);
				return;
			}
			case NRIO_FOLLOWUP_FORMAT: {
				if (!CanFormatCart()) {
					DoError("Quick Format needs a separate\nlaunch from DSi SD or Slot-2.", false);
					return;
				}
				nrio_fat_check check{};
				if (nrioTool_check_report_filesystem(&check) != NRIO_CART_FS_NO_MAP ||
				    check.markers || check.rejected || check.read_errors) {
					DoError("No clean missing-map result.\n"
					        "Go back to Check Cart.", false);
					return;
				}
				const MenuItem items[] = {
					{MenuAction::QuickFormat, "Review Quick Format"},
					{MenuAction::Back, "Exit without formatting"},
				};
				if (PickAction("No FAT map found", items) == MenuAction::QuickFormat &&
				    nrioTool_quick_format(root)) OfferMenuFiles(root);
				return;
			}
			case NRIO_FOLLOWUP_MENU_FILES:
				OfferMenuFiles(root);
				return;
			default:
				return;
		}
	}
}

static __attribute__((noinline)) void RunDiskInstall(const char *root, bool stock) {
    if (!root || nrio_cart_probe_is_foreign() || nrio_slot1_changed()) return;
    const DiskSave state=CheckDiskSave();
    if (!nrio_slot1_allowed()) return;
    if (state==DiskSave::Idle) {
        nrioTool_sd_recovery(stock ? 8 : NRIO_DISK_INSTALL,root);
    } else if (!stock && state==DiskSave::NoMap && wasDSi && sdMounted) {
        nrioTool_sd_recovery(NRIO_DISK_LINKER, root);
    } else if (state==DiskSave::Pending || state==DiskSave::Banked) {
        DoBootXMenu(true,stock);
    } else {
        CartMenuScreen screen;
        diskview::blocked(state);
        CartMenuAccept();
    }
}

// Keep the setup guidance visible while navigating either menu.
template <size_t N>
static MenuAction PickXuluAction(const char *title, const MenuItem (&items)[N]) {
    CartMenuScreen screen;
    diskview::layout();
    return PickAction(title,items);
}

static void RunDiskManager(const char *root) {
    if (!root) return;
    const MenuItem items[] = {
        {MenuAction::DiskReview, "Review / verify (read only)"},
        {MenuAction::SaveBlock0, "Back up block 0"},
        {MenuAction::DiskInstall, "Install / update XuluDisk"},
        {MenuAction::InstallUdisk, "Return to stock uDisk 1.45"},
        {MenuAction::ManualDisk, "Manual XuluDisk review", SetupCartPresent()},
    };
    for (;;) {
        MenuAction action=PickXuluAction("XuluDisk Manager",items);
        switch (action) {
            case MenuAction::DiskReview: nrioTool_sd_recovery(NRIO_DISK_REVIEW,root); break;
            case MenuAction::ManualDisk: ManualDiskInstall(root); break;
            case MenuAction::SaveBlock0: nrioTool_sd_recovery(2,root); break;
            case MenuAction::DiskInstall:
            case MenuAction::InstallUdisk: {
                RunDiskInstall(root,action==MenuAction::InstallUdisk);
                break;
            }
            default: return;
        }
        if (nrio_slot1_changed()) return;
    }
}

extern "C" unsigned nrio_pick_format_size(uint32_t sectors, bool full) {
    const MenuItem items[] = {
        {MenuAction::Cluster64, udisk_format_type(sectors,64)==12 ?
            "FAT12 64 KiB (recommended)" : "FAT16 64 KiB (recommended)"},
        {MenuAction::Cluster32, "FAT16 32 KiB", udisk_format_type(sectors,32)!=0},
        {MenuAction::Cluster16, udisk_format_type(sectors,16)==32 ?
            "FAT32 16 KiB (experimental)" : "FAT16 16 KiB"},
    };
    switch (PickAction(full ? "Full Format" : "Quick Format", items)) {
        case MenuAction::Cluster64: return 64;
        case MenuAction::Cluster32: return 32;
        case MenuAction::Cluster16: return 16;
        default: return 0;
    }
}

static void RunUdiskSetupMenu(const char *backupRoot) {
	const bool canFormat = CanFormatCart();
	const MenuItem items[] = {
		{MenuAction::QuickFormat, "Quick Format", canFormat},
		{MenuAction::FullFormat, "Full Format", canFormat},
		{MenuAction::FormatHelp, "Format unavailable", !canFormat},
		{MenuAction::InstallUdisk, "Install stock uDisk 1.45"},
		{MenuAction::RepairUdisk, "Repair stock uDisk", backupRoot != nullptr},
		{MenuAction::InstallCustomUdisk, "Install custom uDisk", backupRoot != nullptr},
		{MenuAction::SetupStockMenu, "Set up stock XMenu"},
		{MenuAction::CopyXMenu, "Copy stock/custom XMenu"},
		{MenuAction::RemoveUpdater, "Delete old uDisk installer"},
	};
	for (;;) {
		switch (PickAction("uDisk setup", items)) {
			case MenuAction::QuickFormat: if (nrioTool_quick_format(backupRoot)) OfferMenuFiles(backupRoot); break;
			case MenuAction::FullFormat: if (nrioTool_full_format(backupRoot)) OfferMenuFiles(backupRoot); break;
			case MenuAction::FormatHelp:
				DoError("Format needs a separate launch.\n"
				        "Mount DSi SD or use Slot-2.\n"
				        "DS mode needs separate media.\n"
				        "No changes made.", false);
				break;
			case MenuAction::InstallUdisk: nrioTool_sd_recovery(8, backupRoot); break;
			case MenuAction::RepairUdisk: nrioTool_sd_recovery(7, backupRoot); break;
			case MenuAction::InstallCustomUdisk: nrioTool_sd_recovery(11, backupRoot); break;
			case MenuAction::SetupStockMenu: nrioTool_udisk_setup(NRIO_UDISK_STOCK_MENU, backupRoot); break;
			case MenuAction::CopyXMenu: nrioTool_udisk_setup(NRIO_UDISK_COPY_MENU, backupRoot); break;
			case MenuAction::RemoveUpdater: nrioTool_udisk_setup(NRIO_UDISK_REMOVE_UPDATER, backupRoot); break;
			default: return;
		}
	}
}

static void RunAdvancedMenu(const char *startupRecoveryRoot) {
	LoadTopScreen(WarningPosted);
	const MenuItem items[] = {
		{MenuAction::InstallBanner, "Install custom banner"},
		{MenuAction::PatchSafeMode, "Patch safe mode for DSi"},
		{MenuAction::ReplaceSafeMode, "Install/replace safe mode"},
		{MenuAction::PreviewConversion, "Preview cart conversion"},
		{MenuAction::ConvertDirectBoot, "Convert direct-boot cart"},
		{MenuAction::UndoConversion, "Restore saved conversion"},
		{MenuAction::BypassSafeMode, "Bypass safe mode"},
		{MenuAction::UdiskSetup, "uDisk setup"},
		{MenuAction::SaveBlock0, "Dump block 0"},
		{MenuAction::RestoreBlock0, "Restore block 0"},
		{MenuAction::ForceBlock0, "Force restore boot region"},
		{MenuAction::RepairBootPadding, "Repair boot padding"},
		{MenuAction::RestoreArm7, "Restore ARM7 spare"},
		{MenuAction::PatchMainMarker, "Patch main ARM9 marker"},
	};
	while (!ErrorState) {
		switch (PickAction("Advanced NAND tools", items)) {
			case MenuAction::InstallBanner: RunRecoveryAction(1, startupRecoveryRoot); break;
			case MenuAction::PatchSafeMode: RunRecoveryAction(0, startupRecoveryRoot); break;
			case MenuAction::ReplaceSafeMode: RunRecoveryAction(6, startupRecoveryRoot); break;
			case MenuAction::PreviewConversion: RunRecoveryAction(16, startupRecoveryRoot); break;
			case MenuAction::UndoConversion: RunRecoveryAction(17, startupRecoveryRoot); break;
			case MenuAction::ConvertDirectBoot:
				if (const char *root = startupRecoveryRoot ? startupRecoveryRoot : RecoveryStorageRoot())
					RunGuidedSetup(root, nrioTool_sd_recovery(14, root));
				else DoError("Need DSi SD or Slot-2 storage.", false);
				break;
			case MenuAction::BypassSafeMode: RunRecoveryAction(9, startupRecoveryRoot); break;
			case MenuAction::UdiskSetup: RunUdiskSetupMenu(startupRecoveryRoot ? startupRecoveryRoot : RecoveryStorageRoot()); break;
			case MenuAction::SaveBlock0: RunRecoveryAction(2, startupRecoveryRoot); break;
			case MenuAction::RestoreBlock0: RunRecoveryAction(4, startupRecoveryRoot); break;
			case MenuAction::RepairBootPadding: RunRecoveryAction(15, startupRecoveryRoot); break;
			case MenuAction::ForceBlock0:
				if (startupRecoveryRoot || RecoveryStorageRoot()) RunRecoveryAction(13, startupRecoveryRoot);
				else DoError("Need DSi SD or Slot-2 storage.", false);
				break;
			case MenuAction::RestoreArm7: RunRecoveryAction(3, startupRecoveryRoot); break;
			case MenuAction::PatchMainMarker: RunRecoveryAction(12, startupRecoveryRoot); break;
			default: return;
		}
	}
}

static void RunDldiMenu();

static void RunDiagnosticsMenu(const char *startupRecoveryRoot) {
	const char *root = startupRecoveryRoot ? startupRecoveryRoot : RecoveryStorageRoot();
	const bool dsiTests = wasDSi && !startupRecoveryRoot && nrio_slot1_allowed();
	const MenuItem items[] = {
		{MenuAction::CompareC1, "Compare C1 NAND reads", root != nullptr},
		{MenuAction::CompareXMenuMap, "Compare XMenu map", dsiTests},
		{MenuAction::UdiskMapDump, "Dump uDisk map area", dsiTests && sdMounted},

	};
	while (!ErrorState) {
		switch (PickAction("Advanced diagnostics", items)) {
			case MenuAction::CompareC1:
				if (root && !nrioTool_c1_read_test(root)) ErrorState = true;
				break;
			case MenuAction::CompareXMenuMap:
				SelectBotConsole();
				consoleClear();
				puts("Compare XMenu map (read-only)\n");
				nrioTool_compare_xmenu_map();
				puts("\nA or B Back");
				do {
					swiWaitForVBlank();
					scanKeys();
				} while (nrio_slot1_allowed() && !(keysDown() & (KEY_A | KEY_B)));
				break;
			case MenuAction::UdiskMapDump: DumpNand(NandDumpMode::UdiskMap); break;
			default: return;
		}
	}
}

static void RunUtilityMenu(const char *startupRecoveryRoot = nullptr) {
	LoadTopScreen(WarningPosted);
	MenuAction group=MenuAction::Utility;
	const bool recoveryOnly = startupRecoveryRoot != nullptr;
	while (!ErrorState) {
		if (recoveryOnly) ServiceSlot1Change();
		const char *root=recoveryOnly?startupRecoveryRoot:RecoveryStorageRoot();
		const bool recoveryAvailable = root != nullptr;
		const bool foreign = nrio_cart_probe_is_foreign();
		const bool dsiToolsAvailable = wasDSi && !recoveryOnly && !foreign;
		const bool cart=dsiToolsAvailable && nrio_slot1_allowed();
		const bool raw=recoveryAvailable && !foreign;
		const bool cold=wasDSi && SCFGUnlocked && sdMounted;
		const bool checks=cart && SCFGUnlocked && sdMounted && nitroFSMounted;
		const bool advancedChecks=!foreign && (recoveryAvailable || dsiToolsAvailable);
		const bool build=!recoveryOnly || foreign;
		const MenuItem home[] = {
			{MenuAction::CheckCart, "Check Cart"},
			{MenuAction::MenuGroup, "XuluMenu", cart},
			{MenuAction::DiskManager, "XuluDisk Manager", raw},
			{MenuAction::SaveGroup, "Saves", cart && (sdMounted || SCFGUnlocked)},
			{MenuAction::Usb, "Mount USB drive", !foreign && UsbMountAvailable()},
			{MenuAction::CheckGroup, "Diagnostics", checks || advancedChecks || recoveryAvailable || (cart && sdMounted)},
			{MenuAction::RecoveryGroup, "Recovery", raw || cold},
			{MenuAction::ToolsGroup, "More tools", dsiToolsAvailable || build},
		};
		const MenuItem menus[] = {
			{MenuAction::BootCart, "Open file browser", cart},
			{MenuAction::XuluSettings, "Settings", cart},
			{MenuAction::XuluStatus, "Status", cart && nitroFSMounted},
			{MenuAction::InstallFileMenu, "Install XuluMenu (file)", cart && sdMounted && nitroFSMounted},
			{MenuAction::RestoreStockMenu, "Restore stock XMenu", cart && sdMounted},
		};
		const MenuItem saves[] = {
			{MenuAction::SaveSnapshot, "Save snapshot (read only)", cart && sdMounted},
			{MenuAction::BankSetup, "4 Mbit save banks", cart && SCFGUnlocked},
            {MenuAction::Retention, "SRAM battery check", cart && sdMounted},
		};
		const MenuItem diagnostics[] = {
			{MenuAction::BatchChecks, "Run checks (read only)", checks},
			{MenuAction::ReviewB7, "Review B7 files", cart && sdMounted},
			{MenuAction::ExportSupport, "Export support reports", recoveryAvailable},
			{MenuAction::Diagnostics, "Advanced diagnostics", advancedChecks},
            {MenuAction::FatCheck,"Check filesystem",SetupCartPresent()},
		};
		const MenuItem recovery[] = {
			{MenuAction::ExportRecovery, "Export recovery bundle", raw},
			{MenuAction::ColdRecovery, "Recover unbootable cart", cold},
			{MenuAction::Advanced, "Advanced NAND tools", raw},
			{MenuAction::RawSram, "Back up SRAM (read only)", wasDSi && sdMounted && !foreign && nrio_slot1_allowed()},
		};
		const MenuItem tools[] = {
			{MenuAction::BootGm9, "Boot GodMode9Nrio", dsiToolsAvailable},
			{MenuAction::BuildUpdate, "Build Update File", build},
			{MenuAction::Dldi, "DLDI Menu", dsiToolsAvailable},
		};
		MenuAction action;
		switch (group) {
			case MenuAction::MenuGroup: action=PickXuluAction("XuluMenu",menus); break;
			case MenuAction::SaveGroup: action=PickAction("Saves",saves); break;
			case MenuAction::CheckGroup: action=PickAction("Diagnostics",diagnostics); break;
			case MenuAction::RecoveryGroup: action=PickAction("Recovery",recovery); break;
			case MenuAction::ToolsGroup: action=PickAction("More tools",tools); break;
			default: action=PickAction("Utility Menu",home,recoveryOnly); break;
		}
		switch (action) {
			case MenuAction::MenuGroup:
			case MenuAction::SaveGroup:
			case MenuAction::CheckGroup:
			case MenuAction::RecoveryGroup:
			case MenuAction::ToolsGroup:
				group=action;
				break;
			case MenuAction::Back:
				if (group==MenuAction::Utility) return;
				group=MenuAction::Utility;
				break;
			case MenuAction::CartChanged:
				if (recoveryOnly) { group=MenuAction::Utility; continue; }
				return;
			case MenuAction::DiskManager:
				RunDiskManager(root);
				LoadTopScreen(WarningPosted);
				break;
			case MenuAction::Advanced:
				RunAdvancedMenu(startupRecoveryRoot);
				LoadTopScreen(WarningPosted);
				break;
			case MenuAction::Dldi:
				RunDldiMenu();
				if (!ErrorState) LoadTopScreen(WarningPosted);
				break;
			case MenuAction::CheckCart:
				RunGuidedSetup(root, nrioTool_sd_recovery(5, root));
				break;
			case MenuAction::ColdRecovery: RunColdRecovery(); break;
			case MenuAction::ExportSupport:
				if (root)
					nrioTool_export_support(root);
				break;
			case MenuAction::ExportRecovery:
				if (root) {
					LoadTopScreen(true);
					SelectBotConsole();
					nrioTool_export_recovery(root);
					LoadTopScreen(WarningPosted);
				}
				break;
			case MenuAction::BootCart: DoCartBoot(); break;
			case MenuAction::BatchChecks: RunCartChecks(); break;
            case MenuAction::FatCheck: nrio_fat_screen(); break;
			case MenuAction::ReviewB7: ReviewB7(); break;
			case MenuAction::XuluStatus: XuluStatus(); break;
			case MenuAction::InstallFileMenu: InstallXuluMenu(); break;
			case MenuAction::RestoreStockMenu: RestoreStockMenu(); break;
			case MenuAction::BankSetup: nrio_bank_menu(); break;
			case MenuAction::RawSram: nrio_raw_sram_menu(); break;
			case MenuAction::SaveSnapshot: nrio_snapshot_menu(); break;
            case MenuAction::Retention: nrio_retention_menu(); break;
			case MenuAction::XuluSettings: RunXuluSettings(); break;
			case MenuAction::Diagnostics: RunDiagnosticsMenu(startupRecoveryRoot); break;
			case MenuAction::BootGm9: DoGM9iBoot(); break;
			case MenuAction::BuildUpdate: DoUpdateConvert(); break;
			case MenuAction::Usb: DoUsbMount(); break;
			default: return;
		}
	}
}

static void RunStorageRecoveryMenu(const char *root) {
	if (SCFGUnlocked && nrio_slot1_allowed()) enableSlot1();
	if (access(root, F_OK) != 0) mkdir(root, 0777);
	RunUtilityMenu(root);
}

// Read the logical volume through the guarded cart driver. Stay in DSi
// mode so SD writes never depend on a launcher-supplied Slot-1 DLDI.
static __attribute__((noinline)) void DoImageDump() {
    constexpr char path[] = "sd:/nrioFiles/nrio_fatimage_dump.bin";
    constexpr char part[] = "sd:/nrioFiles/nrio_fatimage_dump.part";
    if (!sdMounted || !wasDSi || !nrio_slot1_allowed()) return;
    if (access(path,F_OK)==0 || errno!=ENOENT || access(part,F_OK)==0 || errno!=ENOENT) {
        MessagePage("Backup already exists","Move the existing .bin or .part\nfrom sd:/nrioFiles first.\nnrio_fatimage_dump");
        return;
    }
    OperationPage(false,"Back up FAT image","Checking logical sectors...","Please wait",nullptr);
    const DISC_INTERFACE *disc=nrioTool_open_cart_sectors(false);
    if (!disc) {
        MessagePage("Cannot read cart","Run Check Cart and review\nthe FAT map. No file saved.");
        return;
    }
    struct Close { ~Close() { nrioTool_close_cart_sectors(); WorkspaceEnd(); } } closeCart;
    const u32 sectors=nrio_sector_capacity;
    const u64 bytes=(u64)sectors*512;
    struct statvfs space;
    if (!sectors || bytes>UINT32_MAX) {
        MessagePage("Cannot save one image","Check the volume size.\nA FAT file must fit below 4 GiB.");
        return;
    }
    if (statvfs("sd:/",&space) || (u64)(space.f_frsize ? space.f_frsize : space.f_bsize)*space.f_bavail<bytes) {
        MessagePage("Check SD space","Cannot confirm enough space.\nFree space on the SD and retry.");
        return;
    }
    char body[160];
    snprintf(body,sizeof body,"Logical sectors\t%lu\nSize\t%lu KiB\n#Save to sd:/nrioFiles\nnrio_fatimage_dump.bin\nCart access is read only.",
             (unsigned long)sectors,(unsigned long)((sectors+1)/2));
    OperationPage(false,"Back up FAT image",body,"A  Save","B  Cancel");
    if (!CartMenuAccept() || nrio_slot1_changed()) return;
    int fd=open(part,O_WRONLY|O_CREAT|O_EXCL,0666);
    FILE *file=fd<0 ? nullptr : fdopen(fd,"wb");
    if (!file) {
        if (fd>=0) { close(fd); unlink(part); }
        MessagePage("Cannot create backup","Check SD write access and\nthe nrioFiles folder.");
        return;
    }
    struct Session { const DISC_INTERFACE *disc; FILE *file; u32 total, crc; } job{disc,file,sectors,0};
    const nrio_dump_ops ops{
        [](u32 done,void *ctx) {
            scanKeys();
            if (!nrio_slot1_allowed() || (keysDown() & KEY_B)) return false;
            if (!(done%2048)) {
                const u32 total=static_cast<Session *>(ctx)->total;
                char progress[96];
                snprintf(progress,sizeof progress,"Copied\t%lu%%\n%lu of %lu sectors\nKeep power connected.",
                         (unsigned long)(done*100/total),(unsigned long)done,(unsigned long)total);
                OperationPage(false,"Saving FAT image",progress,"B  Cancel",nullptr);
            }
            return true;
        },
        [](u32 lba,u32 count,void *data,void *ctx) {
            return static_cast<Session *>(ctx)->disc->readSectors(lba,count,data);
        },
        [](const void *data,u32 count,void *ctx) {
            auto *s=static_cast<Session *>(ctx);
            if (!nrio_slot1_allowed()) return false;
            s->crc=crc32(s->crc,static_cast<const Bytef *>(data),512*count);
            return fwrite(data,512,count,s->file)==count;
        }, &job
    };
    alignas(4) static u8 buffer[32*512];
    u32 done=0;
    auto result=nrio_stream_nand_dump(0,sectors,32,buffer,&ops,&done);
    bool closed=fclose(file)==0;
    if (!nrio_slot1_allowed() || !closed || result!=NRIO_DUMP_OK) {
        const char *reason=!nrio_slot1_allowed() ? "Cart removed or changed." :
            !closed || result==NRIO_DUMP_SAVE_FAILED ? "SD write failed." :
            result==NRIO_DUMP_CANCELLED ? "Backup cancelled." : "Cart read failed.";
        snprintf(body,sizeof body,"%s\n%lu of %lu sectors\n%s",reason,
                 (unsigned long)done,(unsigned long)sectors,unlink(part) ? "Check the .part file on SD." : "Partial file removed.");
        MessagePage("FAT backup stopped",body);
        return;
    }
    struct stat st;
    FILE *verify=(!stat(part,&st) && (u64)st.st_size==bytes) ? fopen(part,"rb") : nullptr;
    u32 crc=0, checked=0;
    bool cancelled=false;
    if (verify) {
        while (checked<sectors) {
            scanKeys();
            cancelled=(keysDown()&KEY_B)!=0;
            if (cancelled || !nrio_slot1_allowed()) break;
            if (!(checked%2048)) {
                snprintf(body,sizeof body,"Read back\t%lu%%\n%lu of %lu sectors",
                         (unsigned long)(checked*100/sectors),(unsigned long)checked,(unsigned long)sectors);
                OperationPage(false,"Verifying SD backup",body,"B  Cancel",nullptr);
            }
            const u32 chunk=sectors-checked<32?sectors-checked:32;
            if (fread(buffer,512,chunk,verify)!=chunk) break;
            crc=crc32(crc,buffer,chunk*512);
            checked+=chunk;
        }
        closed=fclose(verify)==0;
    }
    if (cancelled || !nrio_slot1_allowed() || !closed || checked!=sectors || crc!=job.crc) {
        MessagePage(cancelled?"Verification cancelled":"SD verification failed",
                    "Backup not verified.\nKeep the original cart.\nCheck the SD .part file.");
        return;
    }
    if (access(path,F_OK)==0 || errno!=ENOENT || rename(part,path)) {
        MessagePage("Cannot finish backup","Check the SD card and keep\nnrio_fatimage_dump.part");
        return;
    }
    MessagePage("FAT backup complete","Size and CRC32 verified.\nSaved in sd:/nrioFiles\nnrio_fatimage_dump.bin");
}

static void RunDldiMenu() {
    LoadTopScreen(WarningPosted);
    const MenuItem items[] = {
        {MenuAction::DumpFatSector, "Dump FAT sector 0"},
        {MenuAction::DumpFatImage, "Dump FAT image", wasDSi && sdMounted},
        {MenuAction::RestoreFatSector, "Restore FAT sector 0"},
    };
    while (!ErrorState) {
        const MenuAction action=PickAction("DLDI Menu",items);
        if (action==MenuAction::CartChanged || action==MenuAction::Back) return;
        if (action==MenuAction::DumpFatImage) DoImageDump();
        else nrioTool_sector0_action(RecoveryStorageRoot(),action==MenuAction::RestoreFatSector);
    }
}

static void RunDumpMenu() {
	while (!ErrorState) {
		const char *root=RecoveryStorageRoot();
		const bool sd=wasDSi && sdMounted && nrio_slot1_allowed();
		const MenuItem items[] = {
			{MenuAction::SaveBlock0, "Dump block 0", root && nrio_slot1_allowed()},
			{MenuAction::RawSram, "Back up SRAM (read only)", sd},
			{MenuAction::SaveSnapshot, "Save snapshot (read only)", sd},
			{MenuAction::DumpMain, "Dump main SRL", rawNandAvailable},
			{MenuAction::DumpCartRom, "Dump cartridge ROM", RecoveryStorageRoot() != nullptr},
			{MenuAction::DumpStage2, srlLayout.bootleg ? "Dump bootleg SRL" : "Dump Safe Mode SRL", srlLayout.stage2_table != 0},
			{MenuAction::DumpUdisk, "Dump uDisk SRL", srlLayout.udisk_table != 0},
			{MenuAction::DumpFireline, "Dump FireLine OS", srlLayout.fireline && RecoveryStorageRoot()},
			{MenuAction::DumpBanner, "Dump banner", rawNandAvailable},
			{MenuAction::UdiskMapDump, "Dump uDisk map area", sd},
			{MenuAction::DumpFatSector, "Dump FAT sector 0", sd},
			{MenuAction::DumpFatImage, "Dump FAT image", sd},
			{MenuAction::ExportRecovery, "Export recovery bundle", root && nrio_slot1_allowed()},
			{MenuAction::QuickNandDump, "Quick NAND sample (3300)"},
			{MenuAction::FullNandDump, "Full NAND dump to DSi SD", wasDSi},
		};
		switch (PickAction("Dump Cart Data", items)) {
			case MenuAction::SaveBlock0: DoStorageRecovery(2); break;
			case MenuAction::RawSram: nrio_raw_sram_menu(); break;
			case MenuAction::SaveSnapshot: nrio_snapshot_menu(); break;
			case MenuAction::UdiskMapDump: DumpNand(NandDumpMode::UdiskMap); break;
			case MenuAction::DumpFatSector: nrioTool_sector0_action(root,false); break;
			case MenuAction::DumpFatImage: DoImageDump(); break;
			case MenuAction::ExportRecovery:
				if (root) {
					LoadTopScreen(true);
					SelectBotConsole();
					nrioTool_export_recovery(root);
					LoadTopScreen(WarningPosted);
				}
				break;
			case MenuAction::DumpMain: DoNandDump("stage1.bin", STAGE1OFFSET, STAGE1SECTORCOUNT); break;
			case MenuAction::DumpCartRom:
				if (const char *root = RecoveryStorageRoot()) {
					nrio_rom_dump result;
					nrio_dump_cart_rom(root, true, &result);
					puts("\nA or B Back");
					do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
					RefreshSrlLayout();
				}
				break;
			case MenuAction::DumpStage2:
				DoNandDump(srlLayout.bootleg ? "bootleg.nds" : "safe-original.nds", srlLayout.stage2_table);
				break;
			case MenuAction::DumpUdisk: DoNandDump("udisk.nds", srlLayout.udisk_table); break;
			case MenuAction::DumpFireline: DoNandDump("fireline-os.nds", NRIO_FIRELINE_OS_MAP); break;
			case MenuAction::DumpBanner:
				DoNandDump("banner.bin", NRIO_RAW_BANNER_OFFSET, NRIO_RAW_BANNER_BYTES / SECTOR_SIZE, /*padBanner=*/true);
				break;
			case MenuAction::QuickNandDump: DumpNand(NandDumpMode::Quick); break;
			case MenuAction::FullNandDump: DumpNand(NandDumpMode::Full); break;
			default: return;
		}
	}
}

static __attribute__((noinline)) MenuAction MainMenu() {
	const bool supported = !nrio_cart_probe_is_foreign() && nrio_slot1_allowed();
	const MenuItem items[] = {
		{MenuAction::CheckCart, "Check Cart"},
		{MenuAction::InstallFileMenu, "Install XuluMenu", supported && wasDSi && sdMounted},
		{MenuAction::DiskInstall, "Install XuluDisk", supported && RecoveryStorageRoot()},
		{MenuAction::Utility, "Utility Menu"},
		{MenuAction::Dumps, "Dump Cart Data", !nrio_cart_probe_is_foreign()},
		{MenuAction::FileBrowser, "File Browser"},
		{MenuAction::BootXMenu, "Boot XMenu/XuluMenu", CanBootXMenu()},
	};
	return PickAction("Main Menu", items, true);
}

static __attribute__((noinline)) bool MainInstallMenu() {
	if (!wasDSi || !sdMounted || !nrio_slot1_allowed() || nrio_cart_probe_is_foreign()) return false;
	{
		CartMenuScreen screen;
		if (!nitroFSMounted) {
			OperationPage(false,"Menu files unavailable",
			              "Place nrioTool.nds at the\nroot of the SD card.\nLaunch it from there.",
			              "A or B  Back",nullptr);
			CartMenuAccept();
			return false;
		}
		diskview::layout();
		OperationPage(false,"Install XuluMenu",
		              "Install or update xmenu.dat.\nKeep stock menu backups on\nthe cart and SD card.\n"
		              "Game saves stay in place.\n#On uDisk 1.45\nNo firmware update needed.",
		              "A  Install","B  Cancel");
		if (!CartMenuAccept() || nrio_slot1_changed()) return false;
	}
	return InstallXuluMenu();
}

void vblankHandler (void) {
	nrio_slot1_watch_vblank();
	MenuProgressVBlank();

}

int main(int argc, char **argv) {
	launchPath = argc > 0 && argv ? argv[0] : nullptr;
	scanKeys();
	if(keysDown() & KEY_B)autoBootCart = true;
	wasDSi = isDSiMode();
	const bool usbOnly = (keysHeld() & KEY_X) && UsbMountAvailable();
	bool recoveryOnly = (keysHeld() & KEY_L) != 0;
	if (wasDSi && (REG_SCFG_EXT & BIT(31)))SCFGUnlocked = true;
	defaultExceptionHandler();
	BootSplashInit();
	nrio_slot1_watch_start(wasDSi && SCFGUnlocked);
	irqSet(IRQ_VBLANK, vblankHandler);
	if (usbOnly) {
		DoUsbMount();
		fifoSendValue32(FIFO_USER_03, 1);
		return 0;
	}

	sysSetCardOwner(BUS_OWNER_ARM9);
	if (!wasDSi) sysSetCartOwner(BUS_OWNER_ARM7);
	if (wasDSi) MountFATDevices();

	bool startupRecovery = false;
	const bool startupCartReady = WaitForStartupCart(startupRecovery);
	SelectBotConsole();
	consoleClear();
	if (startupCartReady) {
		DrawStartupStatus(autoBootCart);
	} else {
		// Continuing without a cart never arms a later automatic boot.
		autoBootCart = false;
	}
	
	if (startupRecovery) {
		RunColdRecovery();
		consoleClear();
	}
	if (recoveryOnly && !startupRecovery) {
		if (!wasDSi && GetSlot2Storage()) MountFATDevices();
		if (const char *root = RecoveryStorageRoot()) RunStorageRecoveryMenu(root);
		else {
			if (SCFGUnlocked && nrio_slot1_allowed()) enableSlot1();
			RunUdiskSetupMenu(nullptr);
		}
		fifoSendValue32(FIFO_USER_03, 1);
		return 0;
	}
	// A Slot-1 DLDI probes the cart during mount. Reinitialize the bus
	// after the reinsert prompt before letting that driver use it.
	const bool mountAfterCardInit = !wasDSi && !GetSlot2Storage();
	if (!wasDSi && !mountAfterCardInit) MountFATDevices();
	toncset((void*)0x02000000, 0, 0x800);
	const u32 cardStatus = startupCartReady ? CardInit() : 0;
	if (startupCartReady) WorkspaceEnd();
	if (cardStatus && nrio_slot1_allowed()) {
		LoadTopScreen(true);
		if (cardStatus == CARD_INIT_NOT_NCARD) {
			PrintToTop("This is not an N-Card.\n", -1, true);
		} else if (cardStatus == CARD_INIT_HEADER_CRC) {
			PrintToTop("Cart header check failed.\nReseat the cart, then run\nCheck Cart.\n", -1, true);
		} else {
			PrintToTop("Could not start the cart.\nRun Check Cart for details.\n", -1, true);
		}
		WarningPosted = true;
	}
	if (mountAfterCardInit && !nrio_cart_probe_is_foreign()) MountFATDevices();

	if ((!sdMounted && wasDSi) || (!fatMounted && !wasDSi)) {
		DoFATerror(true, wasDSi);
		consoleClear();
		fifoSendValue32(FIFO_USER_03, 1);
		return 0;
	}
	if (startupCartReady) RefreshSrlLayout();
	if (startupCartReady && nrio_slot1_allowed() && !rawNandAvailable && !nrio_cart_probe_is_foreign()) {
		if (!WarningPosted) LoadTopScreen(true);
		PrintToTop("Could not probe Slot-1 NAND.\n", -1, !WarningPosted);
		WarningPosted = true;
	}
	if (rawNandAvailable && cardStatus)
		PrintToTop("Raw NAND available.\n", -1, false);
	if (autoBootCart && wasDSi && !cardStatus && nrio_slot1_allowed()) DoCartBoot();
	
	if (wasDSi) { if(access("sd:/nrioFiles", F_OK) != 0)mkdir("sd:/nrioFiles", 0777); } else { if(access("fat:/nrioFiles", F_OK) != 0)mkdir("fat:/nrioFiles", 0777); }
	
	if (!ErrorState) nrioMenuChime();
	while(1) {
		if (ErrorState) {
			consoleClear();
			fifoSendValue32(FIFO_USER_03, 1);
			if (!isDSiMode())systemShutDown();
			return 0;
		}
		ServiceSlot1Change();
		const MenuAction choice = MainMenu();
		switch (choice) {
			case MenuAction::CartChanged: continue;
            case MenuAction::FileBrowser:
                nrio_file_browser(wasDSi && sdMounted, !wasDSi && fatMounted && GetSlot2Storage(),
                                  !wasDSi && fatMounted && !GetSlot2Storage());
                break;
			case MenuAction::CheckCart:
			case MenuAction::InstallFileMenu:
			case MenuAction::DiskInstall:
			case MenuAction::Utility:
				if (choice == MenuAction::Utility) RunUtilityMenu();
				else if (choice == MenuAction::InstallFileMenu) MainInstallMenu();
				else if (choice == MenuAction::DiskInstall) RunDiskInstall(RecoveryStorageRoot(),false);
				else {
					const char *root = RecoveryStorageRoot();
					RunGuidedSetup(root,nrioTool_sd_recovery(5,root));
				}
				if (!ErrorState && nrio_slot1_allowed()) RefreshSrlLayout();
				if (WarningPosted) LoadTopScreen(true);
				else LoadTopScreen(false);
				break;
			case MenuAction::Dumps: RunDumpMenu(); break;
			case MenuAction::BootXMenu: DoBootXMenu(); break;
			default: ErrorState = true; break;
		}
		swiWaitForVBlank();
    }
	return 0;
}

