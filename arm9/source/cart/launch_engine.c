/*
    NitroHax -- Cheat tool for the Nintendo DS
    Copyright (C) 2008  Michael "Chishm" Chisholm

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <string.h>
#include <nds.h>

#include <stdio.h>
#include <zlib.h>
#include "common/assets/bundle-assets.h"
#include "load_bin.h"
#include "launch_engine.h"
#include "slot1-watch.h"
#include "udisk/menu/udisk-setup-io.h"
#include "read_card.h"
#include "../../../bootloader/source/ram-launch.h"

#define LCDC_BANK_D (u16*)0x06860000

#define TMP_DATA 0x02FFC000

typedef struct sLauncherSettings { u32 cachedChipID; u16 language; u16 allowSD; unsigned long fileCluster; u32 ramImageSize; } tLauncherSettings;

void vramcpy (void* dst, const void* src, int len) {
	u16* dst16 = (u16*)dst;
	u16* src16 = (u16*)src;
	for ( ; len > 0; len -= 2) { *dst16++ = *src16++; }
}

ITCM_CODE void setSCFG(bool allowSD) {
	if (REG_SCFG_EXT & BIT(31)) {
		// MBK settings for NTR mode games
		*((vu32*)REG_MBK1)=0x8D898581;
		*((vu32*)REG_MBK2)=0x91898581;
		*((vu32*)REG_MBK3)=0x91999591;
		*((vu32*)REG_MBK4)=0x91898581;
		*((vu32*)REG_MBK5)=0x91999591;
		REG_MBK6 = 0x00003000;
		REG_MBK7 = 0x00003000;
		REG_MBK8 = 0x00003000;
	}
	if (allowSD) {
		REG_SCFG_EXT=0x03002000;
	} else {
		REG_SCFG_EXT=0x03000000;
	}
	for (int i = 0; i < 8; i++) { while(REG_VCOUNT!=191); while(REG_VCOUNT==191); }
}

static void launchEngine(int language, u32 fileCluster, bool allowSD, u32 ramImageSize) {

	u32 chipID = ramImageSize ? 0 : cardGetId();

	irqDisable(IRQ_ALL);
	// Direct CPU access to VRAM bank D
	VRAM_D_CR = (VRAM_ENABLE | VRAM_D_LCD);
	// Load the loader/patcher into the correct address
	vramcpy (LCDC_BANK_D, load_bin, load_bin_size);
	// Give the VRAM to the ARM7
	VRAM_D_CR = (VRAM_ENABLE | VRAM_D_ARM7_0x06020000);
	// Reset into a passme loop
	REG_EXMEMCNT |= (ARM7_OWNS_ROM | ARM7_OWNS_CARD);
		
	tLauncherSettings* tmpData = (tLauncherSettings*)TMP_DATA;
	tmpData->cachedChipID = chipID;
	tmpData->language = 0xFF;
	tmpData->allowSD = 0x00;
	if (language != -1)tmpData->language = language;
	if (allowSD)tmpData->allowSD = 0x01;
	tmpData->fileCluster = fileCluster;
	tmpData->ramImageSize = ramImageSize;
	DC_FlushRange(tmpData, sizeof(*tmpData));

	if (!ramImageSize) setSCFG(allowSD);
	
	// Return to passme loop
	*(vu32*)0x02FFFFFC = 0;
	*(vu32*)0x02FFFE04 = (u32)0xE59FF018; // ldr pc, 0x02FFFE24
	*(vu32*)0x02FFFE24 = (u32)0x02FFFE04; // Set ARM9 Loop address --> resetARM9(0x02FFFE04);
	resetARM7(0x06020000);
	swiSoftReset();
}



void runLaunchEngine(int language, u32 fileCluster, bool allowSD)
{
    launchEngine(language, fileCluster, allowSD, 0);
}

bool runLaunchEngineFromMemory(const void *rom, u32 size)
{
    if (isDSiMode() || !nrio_ram_image_valid(rom, size)) return false;
    memcpy((void *)NRIO_RAM_IMAGE, rom, size);
    DC_FlushRange((void *)NRIO_RAM_IMAGE, size);
    launchEngine(-1, 0, false, size);
    return false;
}


bool launchBundledXuluMenu(void)
{
    struct nrio_xulu_manifest manifest;
    if (!isDSiMode() || !(REG_SCFG_EXT & BIT(15)) ||
        !nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST, &manifest, sizeof(manifest)) ||
        !manifest.dsi_bytes || manifest.dsi_bytes > NRIO_TWL_LIMIT) return false;

    FILE *file = fopen("nitro:/xulumenu.dsi", "rb");
    if (!file) return false;
    u8 *image = (u8 *)NRIO_TWL_IMAGE;
    bool ok = fread(image, 1, manifest.dsi_bytes, file) == manifest.dsi_bytes &&
              fgetc(file) == EOF && !ferror(file);
    if (fclose(file) || !ok || crc32(0, image, manifest.dsi_bytes) != manifest.dsi_crc ||
        !nrio_twl_image_valid((const u32 *)image, manifest.dsi_bytes)) return false;

    DC_FlushRange(image, manifest.dsi_bytes);
    // A RAM launch with SD enabled selects the four-section DSi handoff.
    launchEngine(-1, 0, true, manifest.dsi_bytes);
    return false;
}

// Read only the root menu on the caller's guarded mount. A zero length
// on success selects the existing stock uDisk path.
const char *stageCartXuluMenu(u32 bytes, u32 *staged)
{
    *staged = 0;
    const char *path = "cart:/xmenu.dat";
    FILE *file = fopen(path, "rb");
    if (!file) return "Cannot open xmenu.dat.";
    u8 prefix[512];
    bool read = fread(prefix, 1, sizeof prefix, file) == sizeof prefix && !ferror(file);
    if (!read || memcmp(prefix+12, "XUFM", 4)) {
        int closed = fclose(file);
        return read && !closed ? NULL : "Cannot read menu header.";
    }
    if (!isDSiMode() || !(REG_SCFG_EXT & BIT(15)) || bytes < 0x4000 || bytes > NRIO_TWL_LIMIT ||
        memcmp(prefix, "XULUMENU\0\0\0\0XUFM01\2", 19)) {
        fclose(file);
        return "Unsupported XuluMenu file.";
    }
    u8 *image = (u8 *)NRIO_TWL_IMAGE;
    memcpy(image, prefix, sizeof prefix);
    bool ok = fread(image+sizeof prefix, 1, bytes-sizeof prefix, file) == bytes-sizeof prefix &&
              fgetc(file) == EOF && !ferror(file);
    if (fclose(file) || !ok || !nrio_slot1_allowed() ||
        !nrio_cart_menu_valid((const u32 *)image, bytes))
        return "Cart menu read or layout error.";

    // These older builds have the same four-section startup as the
    // matching XUTW binaries. Do not infer compatibility from the name.
    const u32 crc = crc32(0, image, bytes);
    struct nrio_xulu_manifest m;
    const bool known = (bytes == 967680 && crc == 0xc8806839) ||
                       (bytes == 968704 && crc == 0xa71b9d02) ||
                       (bytes == 970240 && crc == 0xe1b99490) ||
                       (bytes == 970752 && crc == 0x79837dc6) ||
                       (bytes == 970752 && crc == 0xdf458925) ||
                       (bytes == 971264 && crc == 0x4d59e05b) ||
                       (bytes == 971776 && crc == 0x4f4e9a16) ||
                       (bytes == 971776 && crc == 0xf2d937f7) ||
                       (bytes == 971776 && crc == 0xd4363cd8) ||
                       (bytes == 972288 && crc == 0xb2e68d39) ||
                       (bytes == 972288 && crc == 0x460665c0) ||
                       (bytes == 973824 && crc == 0x1d23d963) ||
                       (bytes == 974336 && crc == 0xdced8e53) ||
                       (bytes == 974336 && crc == 0x52ca5fc9) ||
                       (bytes == 974848 && crc == 0xc0a3c3a3) ||
                       (bytes == 1008640 && crc == 0x3784ecad) ||
                       (bytes == 1012224 && crc == 0xac7869ef) ||
                       (nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST, &m, sizeof m) &&
                        bytes == m.menu_bytes && crc == m.menu_crc);
    if (!known) return "Unrecognized XuluMenu build.";
    if (!nrio_file_matches(path, (struct nrio_file_id){bytes,crc}) || !nrio_slot1_allowed())
        return "Cart menu changed on reread.";
    *staged = bytes;
    return NULL;
}

void launchCartXuluMenu(u32 bytes)
{
    if (!nrio_slot1_allowed() || !isDSiMode() || !(REG_SCFG_EXT & BIT(15)) ||
        !nrio_cart_menu_valid((const u32 *)NRIO_TWL_IMAGE, bytes)) return;
    DC_FlushRange((void *)NRIO_TWL_IMAGE, bytes);
    launchEngine(-1, NRIO_CART_MENU_TAG, true, bytes);
}
