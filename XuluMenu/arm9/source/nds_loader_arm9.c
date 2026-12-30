/*-----------------------------------------------------------------
 Copyright (C) 2005 - 2010
	Michael "Chishm" Chisholm
	Dave "WinterMute" Murphy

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
#include <string.h>
#include <nds.h>
#include <nds/arm9/dldi.h>
#include <sys/stat.h>
#include <limits.h>

#include <unistd.h>
#include <fat.h>
#include <stdio.h>

#include "load_bin.h"
#ifdef XULU_MENU
#include "arload_bin.h"
#include "dual_bin.h"
#include "twlarengine_bin.h"
#include "arengine_bin.h"
#include "../../common/ar.h"
#endif
#ifdef XULU_BRIDGE
#include "udiskloader_bin.h"
#include <zlib.h>
#include "recovery_nriousb_bin.h"
#include "recovery_stage2_bin.h"
#include "recovery_udisk_bin.h"
#define TMP_DATA 0x02300000
#endif

#ifndef _NO_BOOTSTUB_
#include "bootstub_bin.h"
#include "exceptionstub_bin.h"
#endif

#include "nds_loader_arm9.h"
#include "../../common/twl-launch-ipc.h"
#include "../../common/twl-native-boot.h"

#define LCDC_BANK_D (u16*)0x06860000
#define STORED_FILE_CLUSTER (*(((u32*)LCDC_BANK_D) + 1))
#define INIT_DISC (*(((u32*)LCDC_BANK_D) + 2))
#define WANT_TO_PATCH_DLDI (*(((u32*)LCDC_BANK_D) + 3))

#define STORED_FILE_CLUSTER_OFFSET 4 
#define INIT_DISC_OFFSET 8
#define WANT_TO_PATCH_DLDI_OFFSET 12
#define ARG_START_OFFSET 16
#define ARG_SIZE_OFFSET 20
#define HAVE_DSISD_OFFSET 28
#define DSIMODE_OFFSET 32

typedef signed int addr_t;
typedef unsigned char data_t;

#define FIX_ALL	0x01
#define FIX_GLUE	0x02
#define FIX_GOT	0x04
#define FIX_BSS	0x08

enum DldiOffsets {
	DO_magicString = 0x00,			// "\xED\xA5\x8D\xBF Chishm"
	DO_magicToken = 0x00,			// 0xBF8DA5ED
	DO_magicShortString = 0x04,		// " Chishm"
	DO_version = 0x0C,
	DO_driverSize = 0x0D,
	DO_fixSections = 0x0E,
	DO_allocatedSpace = 0x0F,

	DO_friendlyName = 0x10,

	DO_text_start = 0x40,			// Data start
	DO_data_end = 0x44,				// Data end
	DO_glue_start = 0x48,			// Interworking glue start	-- Needs address fixing
	DO_glue_end = 0x4C,				// Interworking glue end
	DO_got_start = 0x50,			// GOT start					-- Needs address fixing
	DO_got_end = 0x54,				// GOT end
	DO_bss_start = 0x58,			// bss start					-- Needs setting to zero
	DO_bss_end = 0x5C,				// bss end

	// IO_INTERFACE data
	DO_ioType = 0x60,
	DO_features = 0x64,
	DO_startup = 0x68,	
	DO_isInserted = 0x6C,	
	DO_readSectors = 0x70,	
	DO_writeSectors = 0x74,
	DO_clearStatus = 0x78,
	DO_shutdown = 0x7C,
	DO_code = 0x80
};

static addr_t readAddr (data_t *mem, addr_t offset) { return ((addr_t*)mem)[offset/sizeof(addr_t)]; }

static void writeAddr (data_t *mem, addr_t offset, addr_t value) { ((addr_t*)mem)[offset/sizeof(addr_t)] = value; }

static void vramcpy (void* dst, const void* src, int len) {
	u16* dst16 = (u16*)dst;
	u16* src16 = (u16*)src;
	
	for ( ; len > 0; len -= 2) { *dst16++ = *src16++; }
}	

static addr_t quickFind (const data_t* data, const data_t* search, size_t dataLen, size_t searchLen) {
	const int* dataChunk = (const int*) data;
	int searchChunk = ((const int*)search)[0];
	addr_t i;
	addr_t dataChunkEnd = (addr_t)(dataLen / sizeof(int));

	for ( i = 0; i < dataChunkEnd; i++) {
		if (dataChunk[i] == searchChunk) {
			if ((i*sizeof(int) + searchLen) > dataLen)return -1;
			if (memcmp (&data[i*sizeof(int)], search, searchLen) == 0)return i*sizeof(int);
		}
	}
	return -1;
}

// Normal DLDI uses "\xED\xA5\x8D\xBF Chishm"
// Bootloader string is different to avoid being patched
static const data_t dldiMagicLoaderString[] = "\xEE\xA5\x8D\xBF Chishm";	// Different to a normal DLDI file

#define DEVICE_TYPE_DLDI 0x49444C44

static bool patchDriver(data_t *binData, u32 binSize, bool clearBSS, u32 target) {
	addr_t memOffset;			// Offset of DLDI after the file is loaded into memory
	addr_t patchOffset;			// Position of patch destination in the file
	addr_t relocationOffset;	// Value added to all offsets within the patch to fix it properly
	addr_t ddmemOffset;			// Original offset used in the DLDI file
	addr_t ddmemStart;			// Start of range that offsets can be in the DLDI file
	addr_t ddmemEnd;			// End of range that offsets can be in the DLDI file
	addr_t ddmemSize;			// Size of range that offsets can be in the DLDI file

	addr_t addrIter;

	data_t *pDH;
	data_t *pAH;

	size_t dldiFileSize = 0;
	
	// Find the DLDI reserved space in the file
	// A staged application has the standard signature. Avoid embedding
	// a second copy of it in XuluMenu itself.
	const data_t *magic = target ? (const data_t*)io_dldi_data : dldiMagicLoaderString;
	patchOffset = quickFind(binData, magic, binSize, sizeof(dldiMagicLoaderString));
	if (patchOffset < 0) return target != 0; // Some homebrew needs no filesystem.
	if (binSize - patchOffset < 0x80) return false; // does not have a DLDI section

	pDH = (data_t*)(io_dldi_data);
	
	pAH = &(binData[patchOffset]);

	if (*((u32*)(pDH + DO_ioType)) == DEVICE_TYPE_DLDI)return false; // No DLDI patch

	if (pDH[DO_driverSize] > pAH[DO_allocatedSpace])return false; // Not enough space for patch
	
	if (pDH[DO_driverSize] > 15) return false;
	dldiFileSize = 1u << pDH[DO_driverSize];
	if (dldiFileSize > binSize - patchOffset) return false;

	memOffset = readAddr (pAH, DO_text_start);
	if (memOffset == 0)memOffset = readAddr (pAH, DO_startup) - DO_code;
	if (target && (u32)memOffset != target + patchOffset) {
        // Some homebrew copies the DLDI reservation into ARM7 WRAM at startup.
        // Relocate for the runtime address, still writing only the staged image.
        if (pAH[DO_allocatedSpace]!=14 || binSize-patchOffset<0x4000 ||
            (u32)readAddr(pAH, DO_ioType)!=DEVICE_TYPE_DLDI) return false;
        if ((u32)memOffset==0x03800000) {
            // GBARunner3 reserves 16 KiB in ARM7 WRAM, but all six default
            // callbacks initially point to the same in-image ARM9 stub.
            if ((u32)readAddr(pAH,DO_data_end)!=0x03804000) return false;
            for (unsigned field=DO_startup;field<=DO_shutdown;field+=4)
                if ((u32)readAddr(pAH,field)!=target+patchOffset+DO_code) return false;
        } else if ((u32)memOffset!=0x0380b000 ||
                   (u32)readAddr(pAH,DO_data_end)!=0x0380f000 ||
                   (u32)readAddr(pAH,DO_startup)!=0x0380b080) return false;
    }
	ddmemOffset = readAddr (pDH, DO_text_start);
	relocationOffset = memOffset - ddmemOffset;

	ddmemStart = readAddr (pDH, DO_text_start);
	ddmemSize = (1 << pDH[DO_driverSize]);
	ddmemEnd = ddmemStart + ddmemSize;

	// Remember how much space is actually reserved
	const u8 capacity = pAH[DO_allocatedSpace];
	// Copy the DLDI patch into the application
	if (target) memcpy(pAH, pDH, dldiFileSize);
	else vramcpy(pAH, pDH, dldiFileSize);
	// VRAM writes must be at least halfword wide.
	((u16*)pAH)[7] = pDH[DO_fixSections] | ((u16)capacity << 8);

	// Fix the section pointers in the header
	writeAddr (pAH, DO_text_start, memOffset);
	writeAddr (pAH, DO_data_end, readAddr (pAH, DO_data_end) + relocationOffset);
	writeAddr (pAH, DO_glue_start, readAddr (pAH, DO_glue_start) + relocationOffset);
	writeAddr (pAH, DO_glue_end, readAddr (pAH, DO_glue_end) + relocationOffset);
	writeAddr (pAH, DO_got_start, readAddr (pAH, DO_got_start) + relocationOffset);
	writeAddr (pAH, DO_got_end, readAddr (pAH, DO_got_end) + relocationOffset);
	writeAddr (pAH, DO_bss_start, readAddr (pAH, DO_bss_start) + relocationOffset);
	writeAddr (pAH, DO_bss_end, readAddr (pAH, DO_bss_end) + relocationOffset);
	// Fix the function pointers in the header
	writeAddr (pAH, DO_startup, readAddr (pAH, DO_startup) + relocationOffset);
	writeAddr (pAH, DO_isInserted, readAddr (pAH, DO_isInserted) + relocationOffset);
	writeAddr (pAH, DO_readSectors, readAddr (pAH, DO_readSectors) + relocationOffset);
	writeAddr (pAH, DO_writeSectors, readAddr (pAH, DO_writeSectors) + relocationOffset);
	writeAddr (pAH, DO_clearStatus, readAddr (pAH, DO_clearStatus) + relocationOffset);
	writeAddr (pAH, DO_shutdown, readAddr (pAH, DO_shutdown) + relocationOffset);

	if (pDH[DO_fixSections] & FIX_ALL) { 
		// Search through and fix pointers within the data section of the file
		for (addrIter = (readAddr(pDH, DO_text_start) - ddmemStart); addrIter < (readAddr(pDH, DO_data_end) - ddmemStart); addrIter++) {
			if ((ddmemStart <= readAddr(pAH, addrIter)) && (readAddr(pAH, addrIter) < ddmemEnd)) {
				writeAddr (pAH, addrIter, readAddr(pAH, addrIter) + relocationOffset);
			}
		}
	}

	if (pDH[DO_fixSections] & FIX_GLUE) { 
		// Search through and fix pointers within the glue section of the file
		for (addrIter = (readAddr(pDH, DO_glue_start) - ddmemStart); addrIter < (readAddr(pDH, DO_glue_end) - ddmemStart); addrIter++) {
			if ((ddmemStart <= readAddr(pAH, addrIter)) && (readAddr(pAH, addrIter) < ddmemEnd)) {
				writeAddr (pAH, addrIter, readAddr(pAH, addrIter) + relocationOffset);
			}
		}
	}

	if (pDH[DO_fixSections] & FIX_GOT) { 
		// Search through and fix pointers within the Global Offset Table section of the file
		for (addrIter = (readAddr(pDH, DO_got_start) - ddmemStart); addrIter < (readAddr(pDH, DO_got_end) - ddmemStart); addrIter++) {
			if ((ddmemStart <= readAddr(pAH, addrIter)) && (readAddr(pAH, addrIter) < ddmemEnd)) {
				writeAddr (pAH, addrIter, readAddr(pAH, addrIter) + relocationOffset);
			}
		}
	}

	if (clearBSS && (pDH[DO_fixSections] & FIX_BSS)) { 
		// Initialise the BSS to 0, only if the disc is being re-inited
		memset (&pAH[readAddr(pDH, DO_bss_start) - ddmemStart] , 0, readAddr(pDH, DO_bss_end) - readAddr(pDH, DO_bss_start));
	}

	return true;
}



static bool dldiPatchLoader(data_t *image, u32 size, bool clearBSS) {
	return patchDriver(image, size, clearBSS, 0);
}

bool patchStagedHomebrew(u8 *image, u32 size, u32 target) {
	return patchDriver(image, size, true, target);
}

#ifdef XULU_BRIDGE
/* The legacy loader expects an uncompressed SRL at TMP_DATA. Only the
 * build-time packing differs from the original recovery path. */
int runSRLbinary(int srlType)
{
	const uint8_t *payload;
	size_t size;
	switch (srlType) {
	case 1:
		payload = recovery_stage2_bin;
		size = recovery_stage2_bin_size;
		break;
	case 2:
		payload = recovery_nriousb_bin;
		size = recovery_nriousb_bin_size;
		break;
	default:
		payload = recovery_udisk_bin;
		size = recovery_udisk_bin_size;
		break;
	}
	if (size < 4) return -1;
	const uLong declared = payload[0] | (u32)payload[1] << 8 |
	                       (u32)payload[2] << 16 | (u32)payload[3] << 24;
	uLongf unpacked = declared;
	if (declared < 0x200 || declared > 0x100000 ||
	    uncompress((Bytef *)TMP_DATA, &unpacked, payload + 4, size - 4) != Z_OK ||
	    unpacked != declared)
		return -1;
	DC_FlushRange((const void *)TMP_DATA, unpacked);

	// Start Bootloader
	irqDisable(IRQ_ALL);
	// Direct CPU access to VRAM bank D
	VRAM_D_CR = (VRAM_ENABLE | VRAM_D_LCD);
	// Load the loader/patcher into the correct address
	vramcpy (LCDC_BANK_D, udiskloader_bin, udiskloader_bin_size);
	// Give the VRAM to the ARM7
	VRAM_D_CR = (VRAM_ENABLE | VRAM_D_ARM7_0x06020000);
	// Reset into a passme loop
	REG_EXMEMCNT = 0xFFFF;
	*((vu32*)0x02FFFFFC) = 0;
	*((vu32*)0x02FFFE04) = (u32)0xE59FF018;
	*((vu32*)0x02FFFE24) = (u32)0x02FFFE04;
	resetARM7(0x06020000);
	swiSoftReset();
	return 0;
}

#endif

static void stage_native_loader(uint32_t slot, uint32_t size, uint32_t headerHash, unsigned mode)
{
    VRAM_D_CR = VRAM_ENABLE | VRAM_D_LCD;
#ifdef XULU_MENU
    if ((mode==0 || mode==XULU_NATIVE_DS_FROM_DSI) && size>0x10000000 && slot!=XULU_DS_HOMEBREW_SLOT) {
        extern uint32_t dual_upper_slot;
        vramcpy(LCDC_BANK_D,arload_bin,arload_bin_size);
        vramcpy(LCDC_BANK_D+DS_STAGE_HALFWORDS,dual_bin,dual_bin_size);
        volatile u32 *config=(volatile u32 *)(LCDC_BANK_D+DS_STAGE_HALFWORDS+0xf00/2);
        config[0]=dual_upper_slot;
        config[1]=ar_selected.count;
        if (ar_selected.count) {
            u16 *ar=LCDC_BANK_D+DS_STAGE_HALFWORDS+DUAL_AR_STAGE/2;
            vramcpy(ar,arengine_bin,arengine_bin_size);
            vramcpy(ar+AR_OFFSET/2,&ar_selected,sizeof ar_selected);
        }
    } else if (ar_native && ar_selected.count && slot!=XULU_DS_HOMEBREW_SLOT && mode==XULU_NATIVE_DSI) {
        _Static_assert(sizeof(ar_selected)+AR_OFFSET==0xc0c,"DSi code list ABI");
        vramcpy(LCDC_BANK_D,load_bin,load_bin_size);
        for (unsigned i=0;i<AR_OFFSET/2;i++) ((volatile u16*)LCDC_BANK_D)[0xc000+i]=0;
        vramcpy(LCDC_BANK_D+0xc000,twlarengine_bin,twlarengine_bin_size);
        vramcpy(LCDC_BANK_D+0xc000+AR_OFFSET/2,&ar_selected,sizeof ar_selected);
        u32 check=2166136261u;
        const volatile u32 *src=(const volatile u32 *)(LCDC_BANK_D+0xc000);
        for (unsigned i=0;i<0xc0c/4;i++) check=(check ^ src[i])*16777619u;
        writeAddr((data_t*)LCDC_BANK_D,0x18c0c,check);
    } else if (!ar_native && ar_selected.count && slot!=XULU_DS_HOMEBREW_SLOT && mode!=XULU_NATIVE_DSI) {
        vramcpy(LCDC_BANK_D,arload_bin,arload_bin_size);
        vramcpy(LCDC_BANK_D+DS_STAGE_HALFWORDS,arengine_bin,arengine_bin_size);
        vramcpy(LCDC_BANK_D+DS_STAGE_HALFWORDS+AR_OFFSET/2,&ar_selected,sizeof ar_selected);
    } else
#endif
    vramcpy(LCDC_BANK_D, load_bin, load_bin_size);
#ifdef XULU_MENU
    // The native cheat engine occupies 06038000..06038c10. Keep the
    // two-map payload at 0603a000, clear of it and the ARM7 map buffer.
    if (mode==XULU_NATIVE_DSI && size>0x10000000 && slot!=XULU_DS_HOMEBREW_SLOT) {
        extern uint32_t dual_upper_slot;
        vramcpy(LCDC_BANK_D+DS_STAGE_HALFWORDS,dual_bin,dual_bin_size);
        volatile u32 *config=(volatile u32 *)(LCDC_BANK_D+DS_STAGE_HALFWORDS+0xf00/2);
        config[0]=dual_upper_slot;
        config[1]=0;
    }
#endif
    writeAddr((data_t *)LCDC_BANK_D, DSIMODE_OFFSET, mode);
    writeAddr((data_t *)LCDC_BANK_D, 36, slot);
    writeAddr((data_t *)LCDC_BANK_D, 40, size);
    writeAddr((data_t *)LCDC_BANK_D, 44, headerHash);
    VRAM_D_CR = VRAM_ENABLE | VRAM_D_ARM7_0x06020000;
    REG_EXMEMCNT |= ARM7_OWNS_ROM | ARM7_OWNS_CARD;
    *(vu32 *)0x02FFFFFC = 0;
    *(vu32 *)0x02FFFE04 = 0xE59FF018;
    *(vu32 *)0x02FFFE24 = 0x02FFFE04;
}

void runNativeRetail(uint32_t slot, uint32_t size, uint32_t headerHash)
{
    irqDisable(IRQ_ALL);
    stage_native_loader(slot, size, headerHash, false);
    resetARM7(XULU_TWL_LOADER_ENTRY);
    swiSoftReset();
}

extern void xulu_twl_enter_passme(void) __attribute__((noreturn));

void runNativeTwlRetail(uint32_t slot, uint32_t size, uint32_t headerHash, bool enhanced)
{
    volatile struct xulu_twl_layout_mailbox *mailbox = XULU_TWL_LAYOUT;
    const u8 saved_vram = VRAM_D_CR;
    const u16 saved_exmem = REG_EXMEMCNT;
    stage_native_loader(slot, size, headerHash,
                        enhanced ? XULU_NATIVE_DSI : XULU_NATIVE_DS_FROM_DSI);
    mailbox->mbk[0] = readAddr((data_t *)load_bin, 0);
    mailbox->ready = 0;
    mailbox->request = XULU_TWL_HANDOFF_PREPARE;
    DC_FlushAll();
    for (unsigned frame = 0; frame < 60; ++frame) {
        swiWaitForVBlank();
        DC_InvalidateRange((const void *)mailbox, sizeof(*mailbox));
        if (mailbox->ready == XULU_TWL_HANDOFF_READY) {
            swiWaitForVBlank();
            irqDisable(IRQ_ALL);
            if (!enhanced && (REG_SCFG_EXT & BIT(31))) setCpuClock(false);
            mailbox->request = XULU_TWL_HANDOFF_RELEASE;
            DC_FlushRange((const void *)mailbox, sizeof(*mailbox));
            xulu_twl_enter_passme();
        }
        if (mailbox->ready == XULU_TWL_HANDOFF_BAD_VRAM) {
            puts("ARM7 could not start the loader.");
            break;
        }
    }
    if (!mailbox->ready) puts("ARM7 handoff reply timed out.");
    mailbox->request = 0;
    DC_FlushRange((const void *)mailbox, sizeof(*mailbox));
    VRAM_D_CR = saved_vram;
    REG_EXMEMCNT = saved_exmem;
}

static eRunNdsRetCode runNds (const void* loader, u32 loaderSize, u32 cluster, bool initDisc, bool dldiPatchNds, int argc, const char** argv, u32 b7Slot) {
	char* argStart;
	u16* argData;
	u16 argTempVal = 0;
	int argSize;
	const char* argChar;

	const u32 previous_irqs = REG_IE;
	const u8 previous_vram = VRAM_D_CR;
	irqDisable(IRQ_ALL);

	// Direct CPU access to VRAM bank C
	VRAM_D_CR = VRAM_ENABLE | VRAM_D_LCD;
	// Load the loader/patcher into the correct address
	vramcpy (LCDC_BANK_D, loader, loaderSize);

	// Set the parameters for the loader
	// STORED_FILE_CLUSTER = cluster;
	writeAddr ((data_t*) LCDC_BANK_D, STORED_FILE_CLUSTER_OFFSET, cluster);
	// INIT_DISC = initDisc;
	writeAddr ((data_t*) LCDC_BANK_D, INIT_DISC_OFFSET, initDisc);

	writeAddr ((data_t*) LCDC_BANK_D, DSIMODE_OFFSET, isDSiMode());
	if(argv[0][0]=='s' && argv[0][1]=='d') {
		dldiPatchNds = false;
		writeAddr ((data_t*) LCDC_BANK_D, HAVE_DSISD_OFFSET, 1);
	}

	writeAddr((data_t *)LCDC_BANK_D, 48, b7Slot); // homebrewB7Slot
	// WANT_TO_PATCH_DLDI = dldiPatchNds;
	writeAddr ((data_t*) LCDC_BANK_D, WANT_TO_PATCH_DLDI_OFFSET, dldiPatchNds);
	// Give arguments to loader
	argStart = (char*)LCDC_BANK_D + readAddr((data_t*)LCDC_BANK_D, ARG_START_OFFSET);
	argStart = (char*)(((int)argStart + 3) & ~3);	// Align to word
	argData = (u16*)argStart;
	argSize = 0;
	
	for (; argc > 0 && *argv; ++argv, --argc)  {
		for (argChar = *argv; *argChar != 0; ++argChar, ++argSize)  {
			if (argSize & 1)  {
				argTempVal |= (*argChar) << 8;
				*argData = argTempVal;
				++argData;
			} else {
				argTempVal = *argChar;
			}
		}
		if (argSize & 1) { *argData = argTempVal; ++argData; }
		argTempVal = 0;
		++argSize;
	}
	
	*argData = argTempVal;
	
	writeAddr ((data_t*) LCDC_BANK_D, ARG_START_OFFSET, (addr_t)argStart - (addr_t)LCDC_BANK_D);
	writeAddr ((data_t*) LCDC_BANK_D, ARG_SIZE_OFFSET, argSize);

	if(dldiPatchNds) {
		// Patch the loader with a DLDI for the card
		if (!dldiPatchLoader((data_t*)LCDC_BANK_D, loaderSize, initDisc)) {
			VRAM_D_CR = previous_vram;
			REG_IE = previous_irqs;
			return RUN_NDS_PATCH_DLDI_FAILED;
		}
	}

	irqDisable(IRQ_ALL);

	// Give the VRAM to the ARM7
	VRAM_D_CR = VRAM_ENABLE | VRAM_D_ARM7_0x06020000;	
	// Reset into a passme loop
	REG_EXMEMCNT |= ARM7_OWNS_ROM | ARM7_OWNS_CARD;
	*((vu32*)0x02FFFFFC) = 0;
	*((vu32*)0x02FFFE04) = (u32)0xE59FF018;
	*((vu32*)0x02FFFE24) = (u32)0x02FFFE04;

	resetARM7(0x06020000);

	swiSoftReset(); 
	return RUN_NDS_OK;
}

eRunNdsRetCode runNdsFileB7(const char *filename, int argc, const char **argv, u32 b7Slot) {
	struct stat st;
	char filePath[PATH_MAX];
	int pathLen;
	const char* args[1];

	
	if (stat (filename, &st) < 0)return RUN_NDS_STAT_FAILED;

	if (argc <= 0 || !argv) {
		// Construct a command line if we weren't supplied with one
		if (!getcwd (filePath, PATH_MAX))return RUN_NDS_GETCWD_FAILED;
		pathLen = strlen (filePath);
		strcpy (filePath + pathLen, filename);
		args[0] = filePath;
		argv = args;
	}

	bool havedsiSD = false;

	if(argv[0][0]=='s' && argv[0][1]=='d') havedsiSD = true;
	
	installBootStub(havedsiSD);

	return runNds (load_bin, load_bin_size, st.st_ino, true, true, argc, argv, b7Slot);
}

eRunNdsRetCode runNdsFile(const char *filename, int argc, const char **argv)
{
    return runNdsFileB7(filename, argc, argv, 0);
}

void(*exceptionstub)(void) = (void(*)(void))0x2FFA000;

bool installBootStub(bool havedsiSD) {
#ifndef _NO_BOOTSTUB_
	extern char *fake_heap_end;
	struct __bootstub *bootstub = (struct __bootstub *)fake_heap_end;
	u32 *bootloader = (u32*)(fake_heap_end+bootstub_bin_size);
	memcpy(bootstub,bootstub_bin,bootstub_bin_size);
	memcpy(bootloader,load_bin,load_bin_size);
	bool ret = false;
	bootloader[8] = isDSiMode();
	if( havedsiSD) {
		ret = true;
		bootloader[3] = 0; // don't dldi patch
		bootloader[7] = 1; // use internal dsi SD code
	} else {
		ret = dldiPatchLoader((data_t*)bootloader, load_bin_size,false);
	}
	bootstub->arm9reboot = (VoidFn)(((u32)bootstub->arm9reboot)+fake_heap_end);
	bootstub->arm7reboot = (VoidFn)(((u32)bootstub->arm7reboot)+fake_heap_end);
	bootstub->bootsize = load_bin_size;
	memcpy(exceptionstub,exceptionstub_bin,exceptionstub_bin_size);
	exceptionstub();
	DC_FlushAll();
	return ret;
#else
	return true;
#endif
}

