#include <nds.h>
#include <fat.h>
#include <nds/arm9/dldi.h>
#include <nds/fifocommon.h>
#include <nds/fifomessages.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <limits.h>
#include <fcntl.h>

#include <string.h>
#include <unistd.h>

#include "ui/ui.h"
#include "ui/picker.h"
#include "ui/disk-save-view.h"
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
#include "cart/slot2-usb.h"
#include "cart/slot1-watch.h"
#include "../nrio-driver/ftl/read-stats.h"
#include "udisk/menu/udisk-setup.h"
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
#include "dump-cart/rom-dump-ui.h"
#include "recovery/region-recovery.h"
#include "recovery_nand/raw_nand.h"
}
extern "C" const u8 usb_mount_bin[] __attribute__((weak));
extern "C" const u8 usb_mount_bin_end[] __attribute__((weak));

#define MAXFILESIZE (u32)0x00200000

#define INITBUFFER  0x02000000

#define CONSOLE_SCREEN_WIDTH 32
#define CONSOLE_SCREEN_HEIGHT 24

#define SECTOR_SIZE 512

#define STAGE1OFFSET (u32)0x400
#define STAGE1SECTORCOUNT 22


#define FALLBACKSIZE 20000


// libnds ARM7 reads the running DSi header's appflags while polling
// touch. Do not use either live application header as cartridge scratch.
alignas(32) static sNDSHeaderExt cartHeader;

DTCM_DATA ALIGN(4) u8 ReadBuffer[SECTOR_SIZE];
DTCM_DATA ALIGN(4) u8 FATBuffer[2048];


// ALIGN(4) u32 CartReadBuffer[512];


DTCM_DATA volatile int BlockTableSize = 0;
DTCM_DATA volatile int cartSize = 0;
DTCM_DATA volatile int ProgressTracker = 0;
DTCM_DATA volatile bool autoBootCart = false;
DTCM_DATA volatile bool SCFGUnlocked = false;
DTCM_DATA volatile bool ErrorState = false;
DTCM_DATA volatile bool fatMounted = false;
DTCM_DATA volatile bool nitroFSMounted = false;
DTCM_DATA volatile bool nrioDLDIMounted = false;
DTCM_DATA volatile bool sdMounted = false;
DTCM_DATA volatile bool wasDSi = false;
DTCM_DATA volatile bool ntrMode = false;
DTCM_DATA volatile bool WarningPosted = false;
DTCM_DATA volatile bool UpdateProgressText = false;

DTCM_DATA char gameTitle[13] = {0};

static nrio_srl_layout srlLayout;
static bool rawNandAvailable;

const char* textBuffer = "X------------------------------X\nX------------------------------X";
const char* textProgressBuffer = "X------------------------------X\nX------------------------------X";

extern bool TopSelected;

ITCM_CODE void SetSCFG() {
	if (REG_SCFG_EXT & BIT(31)) {
		REG_SCFG_EXT &= ~(1UL << 14);
		REG_SCFG_EXT &= ~(1UL << 15);
		for (int i = 0; i < 10; i++) { while(REG_VCOUNT!=191); while(REG_VCOUNT==191); }
	}
}

u64 getBytesFree(const char* drivePath) {
    struct statvfs st;
    statvfs(drivePath, &st);
    return (u64)st.f_bsize * (u64)st.f_bavail;
}

void DoWait(int waitTime = 30) {
	if (waitTime > 0)for (int i = 0; i < waitTime; i++) { swiWaitForVBlank(); }
}

void DoFATerror(bool isFatel, bool isSDError) {
	consoleClear();
	if (isSDError) { printf("SD Init Failed!\n"); } else { printf("FAT Init Failed!\n"); }
	printf("\nPress [A] to exit...\n");
	ErrorState = isFatel;
	while(1) {
		swiWaitForVBlank();
		scanKeys();
		if(keysDown() & KEY_A) return;
	}
}

void DoError(const char* Message, bool isFatal = true) {
	consoleClear();
	printf(Message);
	if (isFatal) { printf("\n\nPress [A] to exit...\n"); } else { printf("\n\nPress [A] to abort...\n"); }
	ErrorState = isFatal;
	while(1) {
		swiWaitForVBlank();
		scanKeys();
		if(keysDown() & KEY_A) return;
	}
}

u32 CardInit(bool Silent = true, bool SkipSlotReset = false) {
	if (!nrio_slot1_allowed()) return 1;
	if (!Silent || !wasDSi)consoleClear();
	DoWait(30);
	if (!wasDSi) {
		/*ALIGN(4) u32 ntrHeader[0x80];
		printf("Checking state of slot1...\n");
		do { swiWaitForVBlank(); getHeader(ntrHeader); } while (ntrHeader[0] != 0xffffffff);
		consoleClear();
		printf("Eject Cart...\n\n");
		do { swiWaitForVBlank(); getHeader(ntrHeader); } while (ntrHeader[0] == 0xffffffff);
		consoleClear();
		Delay half a second for the DS card to stabilise
		DoWait();*/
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
	char gameCode[7] = {0};
	tonccpy(gameTitle, cartHeader.gameTitle, 12);
	tonccpy(gameCode, cartHeader.gameCode, 6);
	u32 CardType;
	memcpy(&CardType,cartHeader.gameTitle + 8,sizeof CardType);
	InitCartNandReadMode(CardType);
	DoWait();
	if (!Silent) {
		if (wasDSi && SCFGUnlocked) { iprintf("SCFG_MC Status:  %2X \n\n", REG_SCFG_MC); }
		iprintf("Detected Cart Name: %12s \n\n", gameTitle);
		iprintf("Detected Cart Game Id: %6s \n\n", gameCode);
		iprintf("Detected Cart Type: %8X \n\n", (unsigned int)CardType);
		printf("Press any button to continue...");
		do { swiWaitForVBlank(); scanKeys(); } while (!keysDown());
	}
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
			nitroFSMounted = nitroFSInit("fat:/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/nds/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/_nds/nrioTool.nds");
			if (!nitroFSMounted)nitroFSMounted = nitroFSInit("fat:/homebrew/nrioTool.nds");
		}
	}
	
}

static void UpdateFileProgress(size_t remaining) {
	if (remaining % 32 == 0) {
		ProgressTracker = (int)remaining;
		UpdateProgressText = true;
	}
}

void DoUpdateConvert() {
	consoleClear();
	printf("Build a stock updater payload?\n\n");
	printf("A Build     B Back\n");
	while (1) {
		swiWaitForVBlank();
		scanKeys();
		if (keysDown() & KEY_A) break;
		if (keysDown() & KEY_B) return;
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
	consoleClear();
	textBuffer = "Building update_converted.bin\n\n";
	textProgressBuffer = "Sectors remaining: ";
	bool ok = output && udisk_build_update_file(src, output, (size_t)bytes, UpdateFileProgress);
	if (output) {
		if (fclose(output)) ok = false;
	} else {
		close(fd);
	}
	fclose(src);
	while (UpdateProgressText) swiWaitForVBlank();
	if (!ok) {
		unlink(temp);
		DoError("Update file write failed.", false);
		return;
	}

	consoleClear();
	puts("Saving update file...");
	enum nrio_file_result result = nrio_file_transfer(temp, dest, true, true, NULL, NULL);
	if (result == NRIO_FILE_RESTORE_FAILED) {
		DoError("Rename failed. Check .BAK\nand NRIOUPD.TMP.", false);
		return;
	}
	unlink(temp);
	if (result != NRIO_FILE_OK && result != NRIO_FILE_OLD_KEPT && result != NRIO_FILE_SOURCE_KEPT) {
		DoError("Could not save converted file.", false);
		return;
	}
	consoleClear();
	puts("Saved update_converted.bin.");
	if (result == NRIO_FILE_OLD_KEPT) puts("Old copy kept as .BAK.");
	puts("\nNo firmware was written.\n\nA or B Back");
	while (1) {
		swiWaitForVBlank();
		scanKeys();
		if (keysDown() & (KEY_A | KEY_B)) return;
	}
}

// Stream bundled files. A fixed RAM buffer can overlap the BIOS payload.
static bool CopyBundledFile(FILE *source, FILE *dest, u32 bytes) {
    u8 buffer[2048];
    while (bytes) {
        u32 chunk = bytes < sizeof(buffer) ? bytes : sizeof(buffer);
        if (fread(buffer, 1, chunk, source) != chunk ||
            fwrite(buffer, 1, chunk, dest) != chunk) return false;
        bytes -= chunk;
    }
    return true;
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
    if (CardInit(true, true) != 0) return "ARM7 passed, ARM9 init failed.";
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

void DoGM9iBoot() {
	consoleClear();
	const char* filename = "sd:/nrioFiles/GM9Nrio.nds";
	if (access(filename, F_OK) != 0 && nitroFSMounted) {
		const char* partial = "sd:/nrioFiles/GM9Nrio.nds.part";
		FILE *src = fopen("nitro:/GM9Nrio.z", "rb");
		if (src) {
			printf("Unpacking GodMode9Nrio to SD.\nPlease wait...\n");
			FILE *dest = fopen(partial, "wb");
			if (dest) {
				bool copied = nrio_unpack_gm9(src, dest);
				if (fclose(dest)) copied = false;
				if (copied && access(filename, F_OK) != 0)
					copied = rename(partial, filename) == 0;
				else
					copied = false;
				if (!copied) {
					remove(partial);
					puts("Could not unpack GodMode9Nrio.");
				}
			}
			fclose(src);
		}
	}
	struct stat st;
	if (stat(filename, &st) == 0 && S_ISREG(st.st_mode)) {
		runLaunchEngine(-1, st.st_ino, true);
		ErrorState = true;
		return;
	}
	puts("GM9Nrio.nds not found.\n\nPress A to return.");
	do {
		swiWaitForVBlank();
		scanKeys();
	} while (!(keysDown() & KEY_A));
}

void DoSaveTestBoot() {
	consoleClear();
	if(access("sd:/nrioFiles/nrioSaveTester.nds", F_OK) != 0 && nitroFSMounted) {
		FILE *src = fopen("nitro:/nrioSaveTester.nds", "rb");
		if (src) {
			FILE *dest = fopen("sd:/nrioFiles/nrioSaveTester.nds", "wb");
			if (dest) {
				fseek(src, 0, SEEK_END);
				u32 fSize = ftell(src);
				fseek(src, 0, SEEK_SET);
				if (fSize < MAXFILESIZE && fSize > 0) {
					printf("nrioSaveTester not found!\n");
					printf("Trying to use NitroFS copy.\n\n");
					printf("Please wait...\n");
					bool copied = CopyBundledFile(src, dest, fSize);
					fclose(src);
					if (fclose(dest)) copied = false;
					if (!copied) remove("sd:/nrioFiles/nrioSaveTester.nds");
				}
			}
		}
	}
	if (access("sd:/nrioFiles/nrioSaveTester.nds", F_OK) == 0) {
		struct stat st;
		char filePath[PATH_MAX];
		int pathLen;
		const char* filename = "sd:/nrioFiles/nrioSaveTester.nds";
		if (stat (filename, &st) < 0) { ErrorState = true; return; }
		if (!getcwd (filePath, PATH_MAX)) { ErrorState = true; return; }
		pathLen = strlen(filename);
		strcpy (filePath + pathLen, filename);
		runLaunchEngine(-1, st.st_ino, true);
		ErrorState = true;
		return;
	} else {
		printf("ERROR:\nnrioSaveTester.nds not found!");
		printf("\n\n\nPress [A] to abort.\n");
		while(1) {
			swiWaitForVBlank();
			scanKeys();
			if(keysDown() & KEY_A)return;
		}
	}
	return;
}


void DoImageDump() {
	consoleClear();
	DoWait(60);
	printf("About to dump FAT image.\n");
	printf("This may take while!.\n\n");
	printf("Press [A] to continue.\n\n");
	printf("Press [B] to abort.\n");
	while(1) {
		swiWaitForVBlank();
		scanKeys();
		if(keysDown() & KEY_A)break;
		if(keysDown() & KEY_B)return;
	}
	if (wasDSi && !sdMounted) {
		MountFATDevices(wasDSi);
		if (!sdMounted) { DoFATerror(true, true); return; }
	}
	u64 CartCapacity = 0;
	struct statvfs st;
	if (statvfs("fat:/", &st) == 0)CartCapacity = (st.f_bsize * st.f_blocks);
	if (CartCapacity > getBytesFree("sd:") || CartCapacity == 0 || getBytesFree("sd:") == 0) {
		consoleClear();
		printf("ERROR: Insufficient free space!\n\n");
		printf("Press [A] to abort.\n");
		while(1) {
			swiWaitForVBlank();
			scanKeys();
			if(keysDown() & KEY_A)return;
		}
	}
	FILE *dest = fopen("sd:/nrioFiles/nrio_fatimage_dump.bin", "wb");
	if (!dest) { DoError("ERROR: Failed to create file!"); return; }
	ProgressTracker = (int)(CartCapacity / 0x800) + 4;
	int ReadSize = ProgressTracker;
	textBuffer = "Dumping sectors to\nnrio_fatimage_dump.bin\n\nPress [B] to abort...\n\n\n";
	textProgressBuffer = "Blocks Remaining: ";
	bool readEndedEarly = false;
	for (int i = 0; i < ReadSize; i++) {
		if (io_dldi_data->ioInterface.readSectors((i * 4), 4, FATBuffer)) {
			fwrite(FATBuffer, 0x800, 1, dest); // Used Region
		} else {
			readEndedEarly = true;
			break;
		}
		ProgressTracker--;
		if (ProgressTracker < 4)ProgressTracker = 0;
		UpdateProgressText = true;
		scanKeys();
		if(keysDown() & KEY_B)break;
	}
	fclose(dest);
	while (UpdateProgressText)swiWaitForVBlank();
	consoleClear();
	if (!readEndedEarly) {
		printf("Image dump finished!\n\n");
	} else {
		printf("Warning: Image dump finished\n early!\n\n");
	}
	printf("Press [A] to return to DLDI menu\n\n");
	printf("Press [B] to exit\n");
	while(1) {
		swiWaitForVBlank();
		scanKeys();
		if(keysDown() & KEY_A) {
			// CardInit();
			return; 
		} else if(keysDown() & KEY_B) { 
			ErrorState = true;
			return;
		}
	}
}

static void PrintPickerLabel(const char *label, unsigned y, unsigned limit);

static void DrawNandDumpScreen(const char *title, const char *detail,
                               const char *line2 = nullptr, const char *line3 = nullptr,
                               const char *buttons = nullptr) {
	SelectBotConsole();
	consoleClear();
	PrintPickerLabel(title, 16, 28);
	if (detail || line2 || line3) {
		const char *lines[] = {detail, line2, line3};
		for (unsigned i = 0; i < 3; ++i)
			if (lines[i]) PrintPickerLabel(lines[i], 72 + 16 * i, 30);
	}
	if (buttons) {
		PrintPickerLabel(buttons, 176, 28);
	}
}

static void NandDumpError(const char *detail, const char *line2 = nullptr) {
	DrawNandDumpScreen("NAND dump stopped", detail, line2, nullptr, "A or B Back");
	do {
		swiWaitForVBlank();
		scanKeys();
	} while (!(keysDown() & (KEY_A | KEY_B)));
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
		char progress[32];
		snprintf(progress, sizeof(progress), "%lu / %lu sectors",
		         (unsigned long)done, (unsigned long)session.sectors);
		MenuProgressQueue(88, progress);
	}
	return true;
}

static void DoTestDump(NandDumpMode mode) {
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

	DrawNandDumpScreen("Raw NAND dump", "Probing raw NAND...");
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

	const char *path = map ? "sd:/nrioFiles/udisk-map.bin" : full ? "sd:/nrioFiles/nrio-full.bin" :
		sdMounted ? "sd:/nrioFiles/nrio_data.bin" : "fat:/nrioFiles/nrio_data.bin";
	const char *partial = map ? "sd:/nrioFiles/udisk-map.part" : full ? "sd:/nrioFiles/nrio-full.part" : path;
	if (sdOnly) {
		struct statvfs space;
		if (access(path, F_OK) == 0 || access(partial, F_OK) == 0) {
			nrio_recovery_shutdown();
			NandDumpError(map ? "Move udisk-map.bin or .part" : "Move nrio-full.bin or .part",
			              "before dumping again.");
			return;
		}
		if (statvfs("sd:/", &space) != 0 ||
		    (u64)space.f_bsize * space.f_bavail < (u64)sectors * NRIO_DUMP_SECTOR_BYTES) {
			nrio_recovery_shutdown();
			NandDumpError("Not enough free space on SD", "or SD space could not be read.");
			return;
		}
	}

	char id[32], size[32];
	snprintf(id, sizeof(id), "NAND ID %08lX", (unsigned long)info.nand_id);
	snprintf(size, sizeof(size), "%lu sectors (%lu KiB)",
	         (unsigned long)sectors, (unsigned long)(sectors / 2));
	DrawNandDumpScreen(map ? "uDisk map area (read-only)" : full ? "Full NAND dump (main data)" : "Quick NAND dump", id, size,
	                   map ? "Save udisk-map.bin to SD." : full ? "Save nrio-full.bin to SD." : "Replaces nrio_data.bin.",
	                   "A Continue  B Back");
	for (;;) {
		swiWaitForVBlank();
		scanKeys();
		if (!nrio_slot1_allowed() || (keysDown() & KEY_B)) {
			nrio_recovery_shutdown();
			return;
		}
		if (keysDown() & KEY_A) break;
	}

	constexpr u32 chunkSectors = 32;
	alignas(4) static u8 buffer[chunkSectors * NRIO_DUMP_SECTOR_BYTES];
	FILE *dest = fopen(partial, "wb");
	if (!dest) {
		nrio_recovery_shutdown();
		NandDumpError("Could not create dump file.");
		return;
	}
	DrawNandDumpScreen(map ? "Dumping uDisk map area" : full ? "Dumping full NAND" :
	                   "Dumping quick NAND sample", "Reading NAND sectors...",
	                   "Starting...", nullptr, "B Cancel");
	NandDumpSession session{dest, sectors, full ? 2048u : 64u};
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
	const auto result = nrio_stream_nand_dump(firstSector, sectors, sdOnly ? chunkSectors : 1, buffer, &ops, &done);
	MenuProgressCancel();
	const bool closed = fclose(dest) == 0;
	nrio_recovery_shutdown();
	const bool changed = !nrio_slot1_allowed();
	const bool finished = result == NRIO_DUMP_OK && closed && !changed;
	const bool published = finished && (!sdOnly || rename(partial, path) == 0);
	char copied[32], readFailure[32];
	snprintf(copied, sizeof(copied), "%lu / %lu sectors",
	         (unsigned long)done, (unsigned long)sectors);
	const char *title = "NAND dump stopped";
	const char *detail;
	const char *file = map ? "Check udisk-map.part on SD." :
	                   full ? "Check nrio-full.part on SD." : "nrio_data.bin may be partial.";
	if (published) {
		title = "NAND dump complete";
		detail = map ? "Saved udisk-map.bin to SD." : full ? "Saved nrio-full.bin to SD." : "Saved nrio_data.bin.";
		file = nullptr;
	} else if (changed) {
		detail = "Cart removed or changed.";
	} else if (!closed || result == NRIO_DUMP_SAVE_FAILED) {
		detail = "Could not save the dump.";
	} else if (result == NRIO_DUMP_READ_FAILED) {
		snprintf(readFailure, sizeof(readFailure), "Read failed near LBA %lX.", (unsigned long)(firstSector + done));
		detail = readFailure;
	} else if (!finished) {
		detail = "Dump cancelled.";
	} else {
		detail = "Could not rename the dump.";
	}
	DrawNandDumpScreen(title, detail, file, copied, "A or B Back");
	do {
		swiWaitForVBlank();
		scanKeys();
	} while (!(keysDown() & (KEY_A | KEY_B)));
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
	gameTitle[0] = 0;
	cartSize = 0;
	BlockTableSize = 0;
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

	consoleClear();
	printf("Dump %s?\n\n", name);
	puts("A Continue  B Back");
	for (;;) {
		swiWaitForVBlank();
		if (nrio_slot1_changed()) return;
		scanKeys();
		const u32 keys = keysDown();
		if (keys & KEY_B) return;
		if (keys & KEY_A) break;
	}

	const char *root = wasDSi ? "sd:/nrioFiles" : "fat:/nrioFiles";
	char path[56], temporary[56], outputName[32];
	const bool numbered = !strcmp(name, "safe-original.nds");
	bool available = false;
	for (unsigned i = 0; i <= (numbered ? 999u : 0u); ++i) {
		if (i == 0) snprintf(outputName, sizeof(outputName), "%s", name);
		else snprintf(outputName, sizeof(outputName), "safe-original-%03u.nds", i);
		snprintf(path, sizeof(path), "%s/%s", root, outputName);
		snprintf(temporary, sizeof(temporary), "%s/%s.part", root, outputName);
		if (access(path, F_OK) != 0 && access(temporary, F_OK) != 0) {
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

	FILE *dest = fopen(temporary, "wb");
	if (!dest) {
		nrio_recovery_shutdown();
		DoError("Could not create the dump file.", false);
		return;
	}
	const u32 sectors = directSectors ? directSectors : NRIO_SRL_MAP_BLOCK / SECTOR_SIZE;
	bool ok = true;
	bool cancelled = false;
	for (u32 i = 0; i < blocks; ++i) {
		scanKeys();
		if (keysDown() & KEY_B) {
			cancelled = true;
			break;
		}
		if (i % 32 == 0 || i + 1 == blocks) {
			consoleClear();
			printf("Dumping %s\nBlock %lu of %lu\n\nB Cancel",
			       name, (unsigned long)i + 1, (unsigned long)blocks);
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
	if (ok && !cancelled) ok = rename(temporary, path) == 0;
	if (!ok || cancelled) {
		remove(temporary);
		if (!cancelled) DoError("Could not read or save the dump.", false);
		return;
	}
	consoleClear();
	printf("Saved %s\n\nA Back", outputName);
	do {
		swiWaitForVBlank();
		scanKeys();
	} while (!(keysDown() & (KEY_A | KEY_B)));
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
extern "C" void nrio_retention_menu(void);
extern "C" void nrio_bank_menu(void);
void RunXuluSettings();
void InstallXuluMenu();
void RestoreStockMenu();
void XuluStatus();
void RunCartChecks();
void ReviewB7();

enum class MenuAction {
	Back, CartChanged, MenuGroup, SaveGroup, CheckGroup, RecoveryGroup, ToolsGroup,
	Utility, Dldi, FileBrowser,
	DumpMain, DumpStage2, DumpUdisk, DumpFireline, DumpBanner, DumpCartRom, Dumps, QuickNandDump, FullNandDump, UdiskMapDump,
	BootCart, BatchChecks, ReviewB7, XuluStatus, InstallFileMenu, RestoreStockMenu, BankSetup, SaveSnapshot, Retention, XuluSettings, BootXMenu, CompareXMenuMap, BootGm9, Usb, Diagnostics,
	CheckCart, ColdRecovery, ExportRecovery, ExportSupport, CompareC1, SaveBlock0, Advanced, BuildUpdate,
	PatchSafeMode, PatchMainMarker, BypassSafeMode, InstallBanner, RestoreArm7, RestoreBlock0, ForceBlock0, RepairBootPadding, ReplaceSafeMode, ConvertDirectBoot, PreviewConversion, UndoConversion, RepairUdisk, UdiskSetup, QuickFormat, FullFormat, Format32kTest,
	DiskManager, DiskReview, DiskInstall, InstallUdisk, InstallCustomUdisk, SetupStockMenu, CopyXMenu, RemoveUpdater,
	DumpFatSector, RestoreFatSector, DumpFatImage, FormatHelp,
};

struct MenuItem {
	MenuAction action;
	const char *label;
	bool available = true;
};

static void PrintPickerLabel(const char *label, unsigned y, unsigned limit) {
	// The console can only position text on eight-pixel tile boundaries.
	const unsigned length = strnlen(label, limit);
	WorkspaceAt(((32 - length) / 2) * 8, y);
	printf("%.*s", (int)length, label);
}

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

static void OfferMenuFiles(const char *root) {
	const MenuItem items[] = {
		{MenuAction::SetupStockMenu, "Set up stock XMenu"},
		{MenuAction::Back, "Keep files / exit"},
	};
	if (!nrio_slot1_changed() && PickAction("Menu files", items) == MenuAction::SetupStockMenu)
		nrioTool_udisk_setup(NRIO_UDISK_STOCK_MENU, root);
}

static void RunGuidedSetup(const char *root, nrio_recovery_followup step) {
	while (root && step != NRIO_FOLLOWUP_NONE && !nrio_slot1_changed()) {
		switch (step) {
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
				step = PickAction("Direct-boot cart", items) == MenuAction::ConvertDirectBoot
				     ? nrioTool_sd_recovery(14, root) : NRIO_FOLLOWUP_NONE;
				break;
			}
			case NRIO_FOLLOWUP_FINALIZE: {
				nrio_fat_check check;
				const auto fs = nrioTool_check_report_filesystem(&check);
				if (fs == NRIO_CART_FS_READY) {
					const MenuItem items[] = {
						{MenuAction::Back, "Keep the existing files"},
						{MenuAction::SetupStockMenu, "Review stock XMenu setup"},
					};
					if (PickAction("FAT map found", items) == MenuAction::SetupStockMenu)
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
				nrio_fat_check check;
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

static void RunDiskManager(const char *root) {
    if (!root) return;
    const MenuItem items[] = {
        {MenuAction::DiskReview, "Review / verify (read only)"},
        {MenuAction::SaveBlock0, "Back up block 0"},
        {MenuAction::DiskInstall, "Install / update XuluDisk"},
        {MenuAction::InstallUdisk, "Return to stock uDisk 1.45"},
    };
    for (;;) {
        MenuAction action=PickAction("XuluDisk Manager",items);
        switch (action) {
            case MenuAction::DiskReview: nrioTool_sd_recovery(NRIO_DISK_REVIEW,root); break;
            case MenuAction::SaveBlock0: nrioTool_sd_recovery(2,root); break;
            case MenuAction::DiskInstall:
            case MenuAction::InstallUdisk: {
                const bool stock=action==MenuAction::InstallUdisk;
                const DiskSave state=CheckDiskSave();
                if (!nrio_slot1_allowed()) return;
                if (state==DiskSave::Idle) {
                    nrioTool_sd_recovery(stock ? 8 : NRIO_DISK_INSTALL,root);
                } else if (state==DiskSave::Pending || state==DiskSave::Banked) {
                    DoBootXMenu(true,stock);
                } else {
                    CartMenuScreen screen;
                    diskview::blocked(state);
                    CartMenuAccept();
                }
                break;
            }
            default: return;
        }
        if (nrio_slot1_changed()) return;
    }
}

static void RunUdiskSetupMenu(const char *backupRoot) {
	const bool canFormat = CanFormatCart();
	const MenuItem items[] = {
		{MenuAction::QuickFormat, "Quick Format N-Card", canFormat},
		{MenuAction::FullFormat, "Full Format N-Card", canFormat},
		{MenuAction::Format32kTest, "Format 32 KiB (experimental)", canFormat},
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
			case MenuAction::Format32kTest: if (nrioTool_test_32k_format(backupRoot)) OfferMenuFiles(backupRoot); break;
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
		{MenuAction::RestoreArm7, "Restore banner ARM7"},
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
			case MenuAction::UdiskMapDump: DoTestDump(NandDumpMode::UdiskMap); break;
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
		};
		const MenuItem recovery[] = {
			{MenuAction::ExportRecovery, "Export recovery bundle", raw},
			{MenuAction::ColdRecovery, "Recover unbootable cart", cold},
			{MenuAction::Advanced, "Advanced NAND tools", raw},
		};
		const MenuItem tools[] = {
			{MenuAction::BootGm9, "Boot GodMode9Nrio", dsiToolsAvailable},
			{MenuAction::BuildUpdate, "Build Update File", build},
			{MenuAction::Dldi, "DLDI Menu", dsiToolsAvailable},
		};
		MenuAction action;
		switch (group) {
			case MenuAction::MenuGroup: action=PickAction("XuluMenu",menus); break;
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
			case MenuAction::ReviewB7: ReviewB7(); break;
			case MenuAction::XuluStatus: XuluStatus(); break;
			case MenuAction::InstallFileMenu: InstallXuluMenu(); break;
			case MenuAction::RestoreStockMenu: RestoreStockMenu(); break;
			case MenuAction::BankSetup: nrio_bank_menu(); break;
			case MenuAction::SaveSnapshot: nrio_snapshot_menu(); break;
            case MenuAction::Retention: nrio_retention_menu(); break;
			case MenuAction::XuluSettings: RunXuluSettings(); break;
			case MenuAction::Diagnostics: RunDiagnosticsMenu(startupRecoveryRoot); break;
			case MenuAction::BootGm9: SetSCFG(); DoGM9iBoot(); break;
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

static bool PrepareDldiAction() {
	if (nrioDLDIMounted) return true;
	consoleClear();
	puts("This action needs DLDI mode.");
	puts("After switching, B exits to");
	puts("the system menu.\n");
	nrio_button_legend("A Continue  B Cancel", nullptr);
	for (;;) {
		swiWaitForVBlank();
		if (!nrio_slot1_allowed()) return false;
		scanKeys();
		const u32 keys = keysDown();
		if (keys & KEY_B) return false;
		if (keys & KEY_A) break;
	}

	ntrMode = true;
	SetSCFG();
	nrioDLDIMounted = fatInitDefault();
	if (!nrioDLDIMounted) {
		DoError("DLDI Init Failed!\n");
		return false;
	}
	struct statvfs st;
	if (!cartSize && statvfs("fat:/", &st) == 0) cartSize = (st.f_bsize * st.f_blocks) / 1024;
	return true;
}

static void RunDldiMenu() {
	LoadTopScreen(WarningPosted);
	const MenuItem items[] = {
		{MenuAction::DumpFatSector, "Dump FAT sector 0"},
		{MenuAction::DumpFatImage, "Dump FAT image"},
		{MenuAction::RestoreFatSector, "Restore FAT sector 0"},
	};
	while (!ErrorState) {
		const MenuAction action = PickAction("DLDI Menu", items, ntrMode);
		if (action == MenuAction::CartChanged) {
			if (ntrMode) ErrorState = true;
			return;
		}
		if (action == MenuAction::Back) {
			if (ntrMode) ErrorState = true;
			return;
		}
		if (action == MenuAction::DumpFatSector || action == MenuAction::RestoreFatSector) {
			if (nrioDLDIMounted) {
				DoError("Exit DLDI mode and relaunch\n"
				        "before accessing FAT sector 0.", false);
			} else {
				nrioTool_sector0_action(RecoveryStorageRoot(), action == MenuAction::RestoreFatSector);
			}
			continue;
		}
		if (action == MenuAction::DumpFatImage && PrepareDldiAction()) DoImageDump();
	}
}

static void RunDumpMenu() {
	while (!ErrorState) {
		const MenuItem items[] = {
			{MenuAction::DumpMain, "Dump main SRL", rawNandAvailable},
			{MenuAction::DumpCartRom, "Dump cartridge ROM", RecoveryStorageRoot() != nullptr},
			{MenuAction::DumpStage2, srlLayout.bootleg ? "Dump bootleg SRL" : "Dump Safe Mode SRL", srlLayout.stage2_table != 0},
			{MenuAction::DumpUdisk, "Dump uDisk SRL", srlLayout.udisk_table != 0},
			{MenuAction::DumpFireline, "Dump FireLine OS", srlLayout.fireline && RecoveryStorageRoot()},
			{MenuAction::DumpBanner, "Dump banner", rawNandAvailable},
			{MenuAction::QuickNandDump, "Quick NAND sample (3300)"},
			{MenuAction::FullNandDump, "Full NAND dump to DSi SD", wasDSi},
		};
		switch (PickAction("Dump Cart Data", items)) {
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
			case MenuAction::QuickNandDump: DoTestDump(NandDumpMode::Quick); break;
			case MenuAction::FullNandDump: DoTestDump(NandDumpMode::Full); break;
			default: return;
		}
	}
}

static MenuAction MainMenu() {
	const MenuItem items[] = {
		{MenuAction::Utility, "Utility Menu"},
		{MenuAction::Dumps, "Dump Cart Data", !nrio_cart_probe_is_foreign()},
		{MenuAction::FileBrowser, "File Browser"},
		{MenuAction::BootXMenu, "Boot XMenu/XuluMenu", CanBootXMenu()},
	};
	return PickAction("Main Menu", items, true);
}

void vblankHandler (void) {
	nrio_slot1_watch_vblank();
	MenuProgressVBlank();
	if (UpdateProgressText) {
		if (TopSelected) {
			SelectBotConsole();
			TopSelected = false;
		}
		consoleClear();
		printf(textBuffer);
		printf(textProgressBuffer);
		iprintf("%d \n", ProgressTracker);
		UpdateProgressText = false;
	}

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
		PrintPickerLabel(autoBootCart ? "Launching XuluMenu" : "Checking Cart", 88, 28);
		PrintPickerLabel("Please wait...", 96, 28);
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
	if (cardStatus && nrio_slot1_allowed()) {
		LoadTopScreen(true);
		if (cardStatus == CARD_INIT_NOT_NCARD) {
			PrintToTop("This is not an N-Card.\n", -1, true);
		} else if (cardStatus == CARD_INIT_HEADER_CRC) {
			const auto *header = &cartHeader;
			PrintToTop("Slot-1 header CRC error (16)\n", -1, true);
			PrintToTop("Header CRC %04X\n", header->headerCRC16, false);
			PrintToTop("Read CRC   %04X\n", swiCRC16(0xFFFF, &cartHeader, 0x15E), false);
		} else {
			PrintToTop("Slot-1 init error: %02X\n", (int)cardStatus, true);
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
		switch (MainMenu()) {
			case MenuAction::CartChanged: continue;
            case MenuAction::FileBrowser:
                nrio_file_browser(wasDSi && sdMounted, !wasDSi && fatMounted && GetSlot2Storage(),
                                  !wasDSi && fatMounted && !GetSlot2Storage());
                break;
			case MenuAction::Utility:
				RunUtilityMenu();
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

