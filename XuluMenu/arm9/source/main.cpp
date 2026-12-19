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
#include <unistd.h>

#include "args.h"
#include "file_browse.h"
#include "browser-state.h"
#include "ui-font.h"
#include "consolebg.h"
#include "iconTitle.h"
#include "menu-audio.h"
#include "nrio_detect.h"
#include "nds_loader_arm9.h"
#include "retail-header.h"
#include "native/launch-status.h"
#include "twl-launch.h"
#include "native/launch.h"

using namespace std;

void InitGUI (bool recovery=false) {
	iconTitleInit();
	videoSetModeSub(MODE_4_2D);
	vramSetBankC(VRAM_C_SUB_BG);
	int bgSub = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 2, 0);
    // Console antialiasing uses one background color. Keep the whole
    // recovery prompt on that color, including its instructions and errors.
    if (!recovery) decompress(consolebgBitmap, bgGetGfxPtr(bgSub), LZ77Vram);
    const unsigned lines=recovery ? 192 : ui::statusHeight;
    dmaFillHalfWords(ui::statusBackground,bgGetGfxPtr(bgSub),256*lines*2);
    bgSetPriority(bgSub, 3);
    ui::initConsole();
    keysSetRepeat(19,3);
}

#ifndef XULU_BRIDGE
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
#ifdef XULU_MENU
	if (!(dsiMode ? xulu_finish_twl_save() : xulu_finish_pending_native_save())) {
#else
	if (dsiMode && !xulu_finish_twl_save()) {
#endif
		puts("Previous save writeback failed.\nPower off and retry.");
		for (;;) swiWaitForVBlank();
	}
	const vector<string> extensionList = dsiMode
		? vector<string>{".nds", ".srl", ".dsi", ".app"} : argsGetExtensionList();
	string selected;
	while(1) {
		string filename = browseForFile(extensionList, selected);
		if (dsiMode) {
			XULU_STEP("Loading...");
			swiWaitForVBlank();
			const XuluNdsKind kind = xuluNdsKind(filename.c_str());
			if (kind == XULU_NDS_TWL_ONLY)
				puts("DSi-exclusive games are unsupported.");
			else if (kind == XULU_NDS_HOMEBREW)
				xulu_launch_twl_homebrew(filename.c_str());
			else
				xulu_launch_twl(filename.c_str(), kind == XULU_NDS_TWL_ENHANCED);
			puts("\nA or B Back");
			do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
			do { swiWaitForVBlank(); scanKeys(); } while (!(keysDown() & (KEY_A | KEY_B)));
			do { swiWaitForVBlank(); scanKeys(); } while (keysHeld() & (KEY_A | KEY_B));
			continue;
		}
		// Construct a command line
		vector<string> argarray;
		if (!argsFillArray(filename, argarray)) {
			iprintf("\n\nInvalid NDS or arg file selected\n");
			continue;
		}
		const XuluNdsKind kind = xuluNdsKind(argarray[0].c_str());
		if (kind == XULU_NDS_RETAIL || kind == XULU_NDS_TWL_ENHANCED) {
			XULU_STEP("Loading...");
			swiWaitForVBlank();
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
				iprintf("\n\nStart failed. Error %i\n", err);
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


#endif

#ifndef XULU_MENU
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

#endif

#ifdef XULU_BRIDGE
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
#endif
#ifdef XULU_MENU
	// We are already the selected file. Never dispatch back to uDisk.
	if (xulu_stock_browser_init() && fatInitDefault()) {
		browser::readState();
		return FileBrowser();
	}
	InitGUI(true);
	puts("N-Card setup failed.");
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
#ifdef XULU_BRIDGE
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
#else
	if (!(KeysHeld & KEY_B)) {
		const char *overridePath = !access("/boot.nds", F_OK) ? "/boot.nds" :
			!access("/udisk.nds", F_OK) ? "/udisk.nds" : nullptr;
		// Stock uDisk selects the first numbered slot and programs its
		// matching SRAM mode and B7 map. Never chainload xmenu.dat as NDS.
		if (overridePath || !access("/autorun1.nds", F_OK) ||
		    !access("/autorun2.nds", F_OK) || !access("/autorun3.nds", F_OK) ||
		    (browser::prefs.value[browser::AutoXMenu] && !access("/xmenu.dat", F_OK))) {
			InitGUI(true);
			if (!ready || !xulu_finish_pending_native_save()) {
				puts(ready ? "Save pending. Autoboot stopped." : "Cart init failed. Boot stopped.");
				puts("Hold B at boot for browser.");
				for (;;) swiWaitForVBlank();
			}
			if (overridePath) return runNdsFile(overridePath, 0, NULL);
			if (runSRLbinary(0) >= 0) return 0;
		}
	}
	return FileBrowser();
#endif
#endif
}
