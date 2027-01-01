/*-----------------------------------------------------------------
 Copyright (C) 2005 - 2013
	Michael "Chishm" Chisholm
	Dave "WinterMute" Murphy
	Claudio "sverx"

 This program is free software; you can redistribute it and/or
 modify it under the terms of the GNU General Public License
 as published by the Free Software Foundation; either version 2
 of the License, or (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

------------------------------------------------------------------*/
#include <nds.h>
#include <stdio.h>
#include <errno.h>
#include <fat.h>
#include <sys/stat.h>
#include <limits.h>

#include <string.h>
#include <strings.h>
#include <unistd.h>

#ifndef XULU_BRIDGE
#include "args.h"
#include "cheats.h"
#include "file_browse.h"
#include "iconTitle.h"
#include "menu-audio.h"
#else
#include <initializer_list>
#include "nrio_detect.h"
#endif
#include "browser-state.h"
#include "ui-font.h"
#include "nds_loader_arm9.h"
#include "retail-header.h"
#include "native/launch-status.h"
#include "twl-launch.h"
#include "native/launch.h"
#ifdef XULU_MENU
#include "share-save.h"
extern "C" {
#include "native/save-files.h"
#include "native/save-type.h"
}
#endif

#ifndef XULU_BRIDGE
using namespace std;
#endif

void InitGUI(bool messageOnly=false) {
#ifdef XULU_BRIDGE
	// Clear any artwork left by the previous loader. Only the lower
	// display is needed for recovery and failure messages.
	videoSetMode(MODE_0_2D);
	BG_PALETTE[0]=ui::statusBackground;
#else
	iconTitleInit(messageOnly);
#endif
	videoSetModeSub(MODE_4_2D);
	vramSetBankC(VRAM_C_SUB_BG);
	int bgSub = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 2, 0);
    if (messageOnly) dmaFillHalfWords(ui::statusBackground,bgGetGfxPtr(bgSub),256*192*2);
    bgSetPriority(bgSub, 3);
    ui::initConsole();
#ifndef XULU_BRIDGE
    if (!messageOnly) startupConsole();
#endif
    keysSetRepeat(19,3);
}

#ifndef XULU_BRIDGE
#ifdef XULU_MENU
static bool chooseCodes(const char *file) {
    const char *err=ar_prepare(file);
    if (!err) return true;
    puts(err);
    puts("A  Play without codes\nB  Back");
    for (;;) {
        swiWaitForVBlank();
        scanKeys();
        if (keysDown()&KEY_B) return false;
        if (keysDown()&KEY_A) return true;
    }
}
#endif
static void waitForBack() {
    puts("\nA or B Back");
    const unsigned keys=KEY_A|KEY_B;
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & keys);
    do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & keys));
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & keys);
}

#ifdef XULU_MENU
static unsigned saveChoiceKeys(unsigned keys) {
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & keys);
    for (;;) {
        swiWaitForVBlank();
        scanKeys();
        unsigned k=keysDown()&keys;
        if (k && !(k&(k-1))) return k;
    }
}

#include "../../common/gba-slot.h"

struct Slot2Header {
    u16 words[96];
    const u8 *bytes() const { return reinterpret_cast<const u8 *>(words); }
    bool valid() const {
        const u8 *p=bytes();
        if (p[0xb2]!=0x96 || swiCRC16(0xffff,const_cast<u8 *>(p+4),156)!=0xcf56) return false;
        unsigned sum=0x19;
        for (unsigned i=0xa0;i<=0xbd;i++) sum+=p[i];
        return !(sum&255);
    }
};

static bool readSlot2(Slot2Header &header) {
    if (isDSiMode()) return false;
    const u16 saved=REG_EXMEMCNT;
    sysSetCartOwner(BUS_OWNER_ARM9);
    const volatile u16 *rom=reinterpret_cast<const volatile u16 *>(0x08000000);
    for (unsigned i=0;i<96;i++) header.words[i]=rom[i];
    REG_EXMEMCNT=saved;
    return header.valid();
}

static bool startSlot2(const Slot2Header &expected) {
    if (!fifoSendValue32(FIFO_USER_03,GBA_SLOT_QUERY)) return false;
    for (int frame=0;frame<30;frame++) {
        swiWaitForVBlank();
        if (!fifoCheckValue32(FIFO_USER_03)) continue;
        if (fifoGetValue32(FIFO_USER_03)!=GBA_SLOT_READY) return false;
        Slot2Header current;
        if (!readSlot2(current) || memcmp(&current,&expected,sizeof current)) return false;

        const bool bottom=PersonalData->gbaScreen;
        if (!fifoSendValue32(FIFO_USER_03,bottom ? GBA_SLOT_BOTTOM : GBA_SLOT_TOP))
            return false;
        // GBATEK DS to GBA sequence. ARM7 performs the final BIOS switch.
        REG_IME=0;
        vramSetBankA(VRAM_A_LCD);
        vramSetBankB(VRAM_B_LCD);
        dmaFillWords(0,VRAM_A,128*1024);
        dmaFillWords(0,VRAM_B,128*1024);
        REG_POWERCNT=bottom ? 0x0003 : 0x8003;
        sysSetCartOwner(BUS_OWNER_ARM7);
        REG_EXMEMCNT &= ~BIT(14);
        for (;;) {
#ifdef __thumb__
            asm volatile("swi 6");
#else
            asm volatile("swi 0x060000");
#endif
        }
    }
    return false;
}

// Return true to use the configured external GBA launcher.
static bool chooseGbaLauncher() {
    Slot2Header cart;
    if (!readSlot2(cart)) return true;
    char title[13]={};
    for (int i=0;i<12;i++) {
        u8 c=cart.bytes()[0xa0+i];
        title[i]=(c>=32 && c<=126) ? c : ' ';
    }
    XULU_STEP("Slot-2 GBA cartridge");
    iprintf("%s\n\nA  Boot cartridge\nX  External launcher\nB  Back\n",title);
    // The browser stopped ARM7 input sampling. X needs live extended keys.
    if (!fifoSendValue32(FIFO_USER_02,1)) return false;
    swiWaitForVBlank();
    swiWaitForVBlank();
    unsigned key=saveChoiceKeys(KEY_A|KEY_X|KEY_B);
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & key);
    fifoSendValue32(FIFO_USER_02,0);
    if (key==KEY_A && !startSlot2(cart)) {
        puts("Cannot start Slot-2.\nCheck cart and try again.");
        waitForBack();
    }
    return key==KEY_X;
}

static void showSaveTime(const char *mode,const struct stat &st) {
    char date[20]="Time unknown";
    struct tm t;
    if (gmtime_r(&st.st_mtime,&t)) strftime(date,sizeof date,"%Y-%m-%d %H:%M",&t);
    printf("%s  %s\n",mode,date);
}

static saves::Pick pickSave(const char *rom,const struct stat *ds,const struct stat &dsi,bool equal) {
    using saves::Pick;
    ui::clearConsole();
    const char *leaf=strrchr(rom,'/');
    printf("Share DS and DSi saves?\n%.26s\n",leaf?leaf+1:rom);
    if (ds) showSaveTime("DS ",*ds);
    showSaveTime("DSi",dsi);
    Pick pick=ds?Pick::DS:Pick::DSi;
    if (ds && !equal) {
        puts("Progress differs. No merge.\nBoth files will be backed up.\nLeft  DS     Right  DSi\nB  Cancel");
        unsigned key=saveChoiceKeys(KEY_LEFT|KEY_RIGHT|KEY_B);
        if (key==KEY_B) return Pick::Cancel;
        pick=key==KEY_LEFT?Pick::DS:Pick::DSi;
        ui::clearConsole();
        puts(pick==Pick::DS?"Keep DS progress?":"Keep DSi progress?");
        showSaveTime(pick==Pick::DS?"DS ":"DSi",pick==Pick::DS?*ds:dsi);
    } else puts(equal?"Both files match.":"Use existing DSi save?");
    puts("Verify backups, then use .SAV\nin both modes. The old\n.dsi.SAV moves to backups.\nA  Confirm    B  Cancel");
    if (saveChoiceKeys(KEY_A|KEY_B)!=KEY_A) return Pick::Cancel;
    puts("Backing up. Keep power on.");
    return pick;
}

static bool prepareShared(const char *file,XuluNdsKind kind) {
    xulu_set_shared_save(false);
    if (kind!=XULU_NDS_TWL_ENHANCED || browser::prefs.value[browser::SeparateDSiSaves]) return true;
    uint8_t header[0x160];
    FILE *f=fopen(file,"rb");
    bool ok=f && fread(header,1,sizeof header,f)==sizeof header && !ferror(f);
    if (!f || fclose(f) || !ok) { puts("Cannot read game header."); waitForBack(); return false; }
    if (header[18]!=2 || header[0x96] || header[0x97]) return true;
    unsigned type=xulu_launch_selector(file,header+12);
    if (!type) return true;
    browser::Path path;
    if (file[0]!='/' && strncmp(file,"fat:/",5)) {
        if (!browser::absoluteName(file,path)) { puts("Save path too long."); waitForBack(); return false; }
        file=path;
    }
    bool cancelled=false;
    const char *error=saves::share(file,header,type,pickSave,time(nullptr),cancelled);
    if (error) { puts(error); waitForBack(); return false; }
    if (cancelled) return false;
    xulu_set_shared_save(true);
    return true;
}
#endif

static bool ConfirmTwlFallback() {
	ui::clearConsole();
	puts("DSi-only header detected.\n");
	puts("This may be a DSi-only game\nor DS-compatible homebrew.\n");
	puts("A Try standard loader\nB Back");
	do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
	for (;;) {
		swiWaitForVBlank();
		scanKeys();
		if (keysDown() & KEY_B) return false;
		if (keysDown() & KEY_A) return true;
	}
}

#ifdef XULU_BANK_CHECK
extern "C" void xulu_bank_check(const char *rom);
#endif

int FileBrowser() {
	InitGUI();
    menuVolume(browser::prefs.value[browser::Chime]?browser::prefs.value[browser::Volume]:0);
    menuCue(MENU_BOOT);
    menuVolume(browser::prefs.value[browser::Volume]);
	const bool dsiMode = isDSiMode();
#ifdef XULU_BANK_CHECK
	string choice;
	while (true) {
		string file = browseForFile({".nds"},choice);
		xulu_bank_check(file.c_str());
		puts("A or B Back");
		do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
		do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
		do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
	}
#endif
	if (!(dsiMode ? xulu_finish_twl_save() : xulu_finish_pending_native_save())) {
		puts("Previous save writeback failed.\nPower off and retry.");
		for (;;) swiWaitForVBlank();
	}
	XULU_STEP("Loading file handlers...");
	vector<string> extensionList=argsGetExtensionList();
    if (dsiMode) extensionList.push_back(".app");
    XULU_STEP("Opening file browser...");
    string selected;
	while(1) {
		bool dsOnce=false, gba=false;
		string filename = browseForFile(extensionList, selected, &dsOnce, &gba);
#ifdef XULU_MENU
        if (gba && !chooseGbaLauncher()) continue;
        xulu_set_shared_save(false);
        ar_selected.count=0;
        ar_native=0;
#endif
        const bool directApp=dsiMode && filename.size()>=4 &&
            !strcasecmp(filename.c_str()+filename.size()-4,".app");
        const bool indirect=gba || (!argsExecutable(filename) && !directApp);
        vector<string> argarray;
        if (indirect || !dsiMode) {
            if (!(gba ? argsGbaShortcut(argarray) : argsFillArray(filename,argarray))) {
                XULU_STEP("Cannot open launcher");
                puts(gba ? "Add /nds/gba.argv or\n/nds/gba.ext, or install\n/_gba/GBARunner3.nds." : "Check file association, path\nand argument length.");
                waitForBack();
                continue;
            }
        }
        // Preserve existing DS .argv retail shortcuts. External handlers
        // must be homebrew so data files never enter retail save setup.
        const bool dsShortcut=!dsiMode && filename.size()>=5 &&
            !strcasecmp(filename.c_str()+filename.size()-5,".argv");
        if (indirect && !dsShortcut && xuluNdsKind(argarray[0].c_str())!=XULU_NDS_HOMEBREW) {
            XULU_STEP("Homebrew launcher required");
            waitForBack();
            continue;
        }
        if (dsiMode && indirect) {
            vector<const char*> args;
            for (const auto& arg:argarray) args.push_back(arg.c_str());
            if (xulu_launch_twl_homebrew(args[0],browser::forceDS(args[0]),args.size(),args.data())!=XULU_TWL_CANCELLED)
                waitForBack();
            continue;
        }
		if (dsiMode) {
			XULU_STEP("Loading...");
			swiWaitForVBlank();
			const XuluNdsKind kind = xuluNdsKind(filename.c_str());
#ifdef XULU_MENU
            if (kind==XULU_NDS_RETAIL || kind==XULU_NDS_TWL_ENHANCED) {
                ar_native=kind==XULU_NDS_TWL_ENHANCED && !dsOnce && !browser::forceDS(filename.c_str());
                if (!chooseCodes(filename.c_str()) || !prepareShared(filename.c_str(),kind)) continue;
            }
#endif
			if (kind == XULU_NDS_HOMEBREW) {
				if (xulu_launch_twl_homebrew(filename.c_str(), dsOnce || browser::forceDS(filename.c_str()),0,nullptr) == XULU_TWL_CANCELLED) continue;
            } else {
                const bool enhanced=kind==XULU_NDS_TWL_ONLY ||
                    (kind==XULU_NDS_TWL_ENHANCED && !dsOnce && !browser::forceDS(filename.c_str()));
                auto result=xulu_launch_twl(filename.c_str(),enhanced);
                if (result==XULU_TWL_OFFER_DS && kind==XULU_NDS_TWL_ENHANCED && enhanced) {
                    puts("DS mode uses the DS save.\nLaunch setting stays DSi.\n\nA  Try DS once    B  Back");
                    const unsigned keys=KEY_A|KEY_B;
                    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & keys);
                    unsigned answer;
                    do { swiWaitForVBlank(); scanKeys(); answer=keysDown()&keys; } while (!answer);
                    if (answer!=KEY_A) continue;
#ifdef XULU_MENU
                    ar_native=0;
                    ar_selected.count=0;
                    if (!chooseCodes(filename.c_str())) continue;
#endif
                    result=xulu_launch_twl(filename.c_str(),false);
                }
                if (result==XULU_TWL_CANCELLED) continue;
            }
			waitForBack();
			continue;
		}
		const XuluNdsKind kind = xuluNdsKind(argarray[0].c_str());
        // Argument files and extension handlers resolve after the picker.
        // Check the actual retail target once, before any save staging.
        if ((kind==XULU_NDS_TWL_ENHANCED || kind==XULU_NDS_TWL_ONLY) &&
            (filename.size()<4 || strcasecmp(filename.c_str()+filename.size()-4,".nds")) &&
            !browserLaunchReview(argarray[0].c_str(),&dsOnce,false)) continue;
		if (kind == XULU_NDS_RETAIL || kind == XULU_NDS_TWL_ENHANCED) {
			XULU_STEP("Loading...");
			swiWaitForVBlank();
#ifdef XULU_MENU
            if (!chooseCodes(argarray[0].c_str()) || !prepareShared(argarray[0].c_str(),kind)) continue;
#endif
			xulu_launch_native_game(argarray[0].c_str());
		} else if (kind != XULU_NDS_TWL_ONLY || ConfirmTwlFallback()) {
			XULU_STEP("Loading...");
			// Make a copy of argarray using C strings, for the sake of runNdsFile
			vector<const char*> c_args;
			for (const auto& arg: argarray) { c_args.push_back(arg.c_str()); }
			// Try to run the NDS file with the given arguments
			if (kind == XULU_NDS_HOMEBREW) {
				xulu_launch_homebrew(c_args[0], c_args.size(), c_args.data());
			} else {
				int err = runNdsFile(c_args[0], c_args.size(), c_args.data());
				puts(xulu_loader_error(err));
				if (XULU_VERBOSE) iprintf("Loader error %i\n",err);
				waitForBack();
			}
		}
		argarray.clear();
		while (1) {
			swiWaitForVBlank();
			scanKeys();
			if (!(keysHeld() & KEY_A)) break;
		}
	}
}

#else
int RecoveryPrompt(bool mountFailed) {
	InitGUI(true);
	puts("Stock uDisk recovery");
	puts(mountFailed ? "N-Card filesystem did not mount.\n" : "L + R held at startup.\n");
	puts("A Boot built-in uDisk\n");
	puts("Hold START + SELECT with A\nfor uDisk's format menu.");
	for (;;) {
		swiWaitForVBlank();
		scanKeys();
		if (keysDown() & KEY_A) {
			if (runSRLbinary(0) < 0)
				puts("\nCould not unpack stock uDisk.");
		}
	}
}

// Only our own file menu is a known homebrew target. Stock XMenu and
// numbered slots require the mapper and save commands in stock uDisk.
enum class FileMenu { Missing, Stock, Xulu, Invalid };
static FileMenu identifyMenu() {
	struct stat st;
	if (stat("/xmenu.dat",&st)) return errno==ENOENT ? FileMenu::Missing : FileMenu::Invalid;
	if (!S_ISREG(st.st_mode) || st.st_size<0x214) return FileMenu::Invalid;
	FILE *file=fopen("/xmenu.dat","rb");
	if (!file) return FileMenu::Invalid;
	uint32_t header[0x214/4];
	bool read=fread(header,1,sizeof(header),file)==sizeof(header);
	if (fclose(file) || !read) return FileMenu::Invalid;
	if (memcmp(header,"XULUMENU",8)) return FileMenu::Stock;
	if (memcmp(header+3,"XUFM01\2",7) || header[0x210/4]!=(uint32_t)st.st_size)
		return FileMenu::Invalid;
	for (int i : {0x20,0x30,0x1c0,0x1d0}) {
		const uint32_t *section=header+i/4;
		if (section[0]<0x4000 || section[0]>=header[0x210/4] || !section[3] ||
		    section[3]>header[0x210/4]-section[0]) return FileMenu::Invalid;
	}
	return FileMenu::Xulu;
}
#endif

int main(void) {
#ifndef XULU_BRIDGE
	// The DSi entry mounts the N-Card directly through the linked driver.
	if (isDSiMode()) {
		if (xulu_mount_twl_cart()) {
			browser::readState();
			return FileBrowser();
		}
		InitGUI(true);
		puts(xulu_twl_mount_error());
		puts("Power off to exit.");
		for (;;) swiWaitForVBlank();
	}
	// We are already the selected file. Never dispatch back to uDisk.
	if (xulu_stock_browser_init() && xulu_mount_ds_cart()) {
		browser::readState();
		return FileBrowser();
	}
	InitGUI(true);
	puts("Cannot open the N-Card.\nPower off and reseat the cart.");
	for (;;) swiWaitForVBlank();
#else
	// Keep the recovery and Slot-2 paths ahead of the filesystem.
	scanKeys();
	u32 KeysHeld = keysHeld();
	if ((KeysHeld & KEY_L) && (KeysHeld & KEY_R) && (KeysHeld & KEY_A) && (KeysHeld & KEY_B) && (KeysHeld & KEY_UP)) {
		return runSRLbinary(1); // Recovery option if need to boot stage2. (only accessible if XuluMenu boots before stage2. Aka, N-Cards setup as bootleg games)
	} else if ((KeysHeld & KEY_L) && (KeysHeld & KEY_R)) {
		return RecoveryPrompt(false); // Recovery option if FAT init hangs
	}
	nrio_usb_type_t usb = nrio_usb_detect();
	if (!(KeysHeld & KEY_SELECT) && !(KeysHeld & KEY_B) && (usb.board_type != 0)) {
		return runSRLbinary(2); // New open source version of uDisk with better performance/Linux compatiblity. Courtasy of asiekierka
	}
	// Retail uses the same cart setup commands as stock uDisk.
	const bool ready=xulu_stock_browser_init();
	if (!fatInitDefault()) return RecoveryPrompt(true);
	browser::readState();
	const bool bypass=KeysHeld & KEY_B;
	const char *target=nullptr;
	bool stock=false;
	if (!bypass) {
		if (!access("/boot.nds", F_OK)) target="/boot.nds";
		else if (!access("/udisk.nds", F_OK)) target="/udisk.nds";
		else stock=!access("/autorun1.nds", F_OK) || !access("/autorun2.nds", F_OK) ||
			!access("/autorun3.nds", F_OK);
	}
	bool fileMenu=false;
	if (!target && !stock) {
		const FileMenu menu=identifyMenu();
		fileMenu=menu==FileMenu::Xulu;
		if (fileMenu) target="/xmenu.dat";
		stock=!bypass && menu==FileMenu::Stock && browser::prefs.value[browser::AutoXMenu];
	}
	InitGUI(true);
	if (!target && !stock) puts("Check xmenu.dat or Auto XMenu.");
	// The new menu commits the pending save itself on both DS and DSi.
	else if (!ready || (!fileMenu && !xulu_finish_pending_native_save())) puts("Save or cart check failed.");
	else {
		if (target) runNdsFile(target,0,NULL);
		else runSRLbinary(0);
		puts("Could not start menu.");
	}
	puts("L+R at boot for recovery.");
	for (;;) swiWaitForVBlank();
#endif
}
