/*-----------------------------------------------------------------
 boot.c

 BootLoader
 Loads a file into memory and runs it

 All resetMemory and startBinary functions are based
 on the MultiNDS loader by Darkain.
 Original source available at:
 http://cvs.sourceforge.net/viewcvs.py/ndslib/ndslib/examples/loader/boot/main.cpp

License:
 Copyright (C) 2005  Michael "Chishm" Chisholm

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

 If you use this code, please give due credit and email me about your
 project at chishm@hotmail.com

Helpful information:
 This code runs from VRAM bank C on ARM7
------------------------------------------------------------------*/

#include <nds/ndstypes.h>
#include <nds/dma.h>
#include <nds/system.h>
#include <nds/interrupts.h>
#include <nds/ipc.h>
#include <nds/timers.h>
#include <nds/memory.h>
#include <nds/arm7/audio.h>
#include <stddef.h>
#include "fat.h"
#include "dldi_patcher.h"
#include "card.h"
#include "boot.h"
#include "sdmmc.h"
#include "nds/card.h"
#include "retail_boot.h"
#include "../../common/ar.h"
#include "dsi-nds-peripherals.h"
#include "../../common/twl-native-boot.h"
#include "../../arm9/nrio-driver/card/nand_ecc.h"
#ifndef XULU_NTR_SECURE
#define XULU_NTR_SECURE 1
#endif
#if XULU_NTR_SECURE
#include "decrypt.h"
#endif

void arm7clearRAM();

//+++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
// Important things
#define TEMP_MEM 0x02FFD000
#define DS_TEMP_MEM 0x023FD000
#define DS_HEAD 0x023FFE00
#define DS_START_FLAG (*(vu8 *)0x023FFDFB)
#define DS_RAM_REQUEST 0x25
#define TWL_HEAD 0x02FFE000
#define NDS_HEAD 0x02FFFE00
#define TEMP_ARM9_START_ADDRESS (*(vu32*)0x02FFFFF4)


const char* bootName = "BOOT.NDS";

extern unsigned long _start;
extern unsigned long storedFileCluster;
extern unsigned long initDisc;
extern unsigned long wantToPatchDLDI;
extern unsigned long argStart;
extern unsigned long argSize;
extern unsigned long dsiSD;
extern unsigned long dsiMode;
#include "../../dual/profiles.h"
extern unsigned long retailSlot, retailSize, retailHeaderHash, homebrewB7Slot;

#define FW_READ        0x03

//---------------------------------------------------------------------------------
void cardWriteCommand(const u8 *command) {
//---------------------------------------------------------------------------------
	int index;

	REG_AUXSPICNTH = CARD_CR1_ENABLE | CARD_CR1_IRQ;

	for (index = 0; index < 8; index++) {
		REG_CARD_COMMAND[7-index] = command[index];
	}
}

//---------------------------------------------------------------------------------
void cardPolledTransfer(u32 flags, u32 *destination, u32 length, const u8 *command) {
//---------------------------------------------------------------------------------
	u32 data;
	cardWriteCommand(command);
	REG_ROMCTRL = flags;
	u32 * target = destination + length;
	do {
		// Read data if available
		if (REG_ROMCTRL & CARD_DATA_READY) {
			data=REG_CARD_DATA_RD;
			if (NULL != destination && destination < target)
				*destination++ = data;
		}
	} while (REG_ROMCTRL & CARD_BUSY);
}

//---------------------------------------------------------------------------------
void cardParamCommand (u8 command, u32 parameter, u32 flags, u32 *destination, u32 length) {
//---------------------------------------------------------------------------------
	u8 cmdData[8];
	
	cmdData[7] = (u8) command;
	cmdData[6] = (u8) (parameter >> 24);
	cmdData[5] = (u8) (parameter >> 16);
	cmdData[4] = (u8) (parameter >>  8);
	cmdData[3] = (u8) (parameter >>  0);
	cmdData[2] = 0;
	cmdData[1] = 0;
	cmdData[0] = 0;

	cardPolledTransfer(flags, destination, length, cmdData);
}

//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
// Firmware stuff
void boot_readFirmware (uint32 address, uint8 * buffer, uint32 size) {
  uint32 index;

  // Read command
  while (REG_SPICNT & SPI_BUSY);
  REG_SPICNT = SPI_ENABLE | SPI_CONTINUOUS | SPI_DEVICE_NVRAM;
  REG_SPIDATA = FW_READ;
  while (REG_SPICNT & SPI_BUSY);

  // Set the address
  REG_SPIDATA =  (address>>16) & 0xFF;
  while (REG_SPICNT & SPI_BUSY);
  REG_SPIDATA =  (address>>8) & 0xFF;
  while (REG_SPICNT & SPI_BUSY);
  REG_SPIDATA =  (address) & 0xFF;
  while (REG_SPICNT & SPI_BUSY);

  for (index = 0; index < size; index++) {
    REG_SPIDATA = 0;
    while (REG_SPICNT & SPI_BUSY);
    buffer[index] = REG_SPIDATA & 0xFF;
  }
  REG_SPICNT = 0;
}


static inline void copyLoop (u32* dest, const u32* src, u32 size) {
	size = (size +3) & ~3;
	do {
		*dest++ = *src++;
	} while (size -= 4);
}

//#define resetCpu() __asm volatile("\tswi 0x000000\n");

static char boot_nds[] = "fat:/boot.nds";
static unsigned long argbuf[4];
/*-------------------------------------------------------------------------
passArgs_ARM7
Copies the command line arguments to the end of the ARM9 binary,
then sets a flag in memory for the loaded NDS to use
--------------------------------------------------------------------------*/
void passArgs_ARM7 (void) {
	u32 ARM9_DST = *((u32*)(NDS_HEAD + 0x028));
	u32 ARM9_LEN = *((u32*)(NDS_HEAD + 0x02C));
	u32* argSrc;
	u32* argDst;

	if (!argStart || !argSize) {

		char *arg = boot_nds;
		argSize = __builtin_strlen(boot_nds);

		if (dsiSD) {
			arg++;
			arg[0] = 's';
			arg[1] = 'd';
		}
		__builtin_memcpy(argbuf,arg,argSize+1);
		argSrc = argbuf;
	} else {
		argSrc = (u32*)(argStart + (int)&_start);
	}

	if ( ARM9_DST == 0 && ARM9_LEN == 0) {
		ARM9_DST = *((u32*)(NDS_HEAD + 0x038));
		ARM9_LEN = *((u32*)(NDS_HEAD + 0x03C));
	}


	argDst = (u32*)((ARM9_DST + ARM9_LEN + 3) & ~3);		// Word aligned

	if (dsiMode && (*(u8*)(NDS_HEAD + 0x012) & BIT(1)))
	{
		u32 ARM9i_DST = *((u32*)(TWL_HEAD + 0x1C8));
		u32 ARM9i_LEN = *((u32*)(TWL_HEAD + 0x1CC));
		if (ARM9i_LEN)
		{
			u32* argDst2 = (u32*)((ARM9i_DST + ARM9i_LEN + 3) & ~3);		// Word aligned
			if (argDst2 > argDst)
				argDst = argDst2;
		}
	}

	copyLoop(argDst, argSrc, argSize);

	__system_argv->argvMagic = ARGV_MAGIC;
	__system_argv->commandLine = (char*)argDst;
	__system_argv->length = argSize;
}

/*-------------------------------------------------------------------------
resetMemory_ARM7
Clears all of the NDS's RAM that is visible to the ARM7
Written by Darkain.
Modified by Chishm:
 * Added STMIA clear mem loop
--------------------------------------------------------------------------*/
static void clear_words(u32 begin, u32 end)
{
    for (volatile u32 *word = (volatile u32 *)begin; word < (volatile u32 *)end; ++word)
        *word = 0;
}

void resetMemory_ARM7(bool twl)
{
	int i;
	u8 settings1, settings2;
	u32 settingsOffset = 0;

	REG_IME = 0;

	for (i=0; i<16; i++) {
		SCHANNEL_CR(i) = 0;
		SCHANNEL_TIMER(i) = 0;
		SCHANNEL_SOURCE(i) = 0;
		SCHANNEL_LENGTH(i) = 0;
	}

	REG_SOUNDCNT = 0;

	//clear out ARM7 DMA channels and timers
	for (i=0; i<4; i++) {
		DMA_CR(i) = 0;
		DMA_SRC(i) = 0;
		DMA_DEST(i) = 0;
		TIMER_CR(i) = 0;
		TIMER_DATA(i) = 0;
	}

    if (twl) {
        // Keep TWLCFG, the staged binaries and the high boot headers.
        clear_words(XULU_TWL_RAM_BEGIN, XULU_TWL_STAGE_BASE);
        clear_words(XULU_TWL_STAGE_END, XULU_TWL_RAM_END);
        clear_words(0x037f8000, 0x03810000);
    } else arm7clearRAM();

	REG_IE = 0;
	REG_IF = ~0;
	(*(vu32*)(0x04000000-4)) = 0;  //IRQ_HANDLER ARM7 version
	(*(vu32*)(0x04000000-8)) = ~0; //VBLANK_INTR_WAIT_FLAGS, ARM7 version
	REG_POWERCNT = 1;  //turn off power to stuff
    if (twl) return;

	// Get settings location
	boot_readFirmware((u32)0x00020, (u8*)&settingsOffset, 0x2);
	settingsOffset *= 8;

	// Reload DS Firmware settings
	boot_readFirmware(settingsOffset + 0x070, &settings1, 0x1);
	boot_readFirmware(settingsOffset + 0x170, &settings2, 0x1);

	if ((settings1 & 0x7F) == ((settings2+1) & 0x7F)) {
		boot_readFirmware(settingsOffset + 0x000, (u8*)0x02FFFC80, 0x70);
	} else {
		boot_readFirmware(settingsOffset + 0x100, (u8*)0x02FFFC80, 0x70);
	}

	((vu32*)0x040044f0)[2] = 0x202DDD1D;
	((vu32*)0x040044f0)[3] = 0xE1A00005;
	while((*(vu32*)0x04004400) & 0x2000000);

}


void loadBinary_ARM7 (u32 fileCluster)
{
	u32 ndsHeader[0x170>>2];

	// read NDS header
	fileRead ((char*)ndsHeader, fileCluster, 0, 0x170);
	// read ARM9 info from NDS header
	u32 ARM9_SRC = ndsHeader[0x020>>2];
	char* ARM9_DST = (char*)ndsHeader[0x028>>2];
	u32 ARM9_LEN = ndsHeader[0x02C>>2];
	// read ARM7 info from NDS header
	u32 ARM7_SRC = ndsHeader[0x030>>2];
	char* ARM7_DST = (char*)ndsHeader[0x038>>2];
	u32 ARM7_LEN = ndsHeader[0x03C>>2];

	// Load binaries into memory
	fileRead(ARM9_DST, fileCluster, ARM9_SRC, ARM9_LEN);
#if XULU_NTR_SECURE
	xulu_decrypt_secure_area((u8*)ARM9_DST, ARM9_LEN, (const u8*)ndsHeader);
#endif
	fileRead(ARM7_DST, fileCluster, ARM7_SRC, ARM7_LEN);

	// first copy the header to its proper location, excluding
	// the ARM9 start address, so as not to start it
	TEMP_ARM9_START_ADDRESS = ndsHeader[0x024>>2];		// Store for later
	ndsHeader[0x024>>2] = 0;
	dmaCopyWords(3, (void*)ndsHeader, (void*)NDS_HEAD, 0x170);

	if (dsiMode && (ndsHeader[0x10>>2]&BIT(16+1)))
	{
		// Read full TWL header
		fileRead((char*)TWL_HEAD, fileCluster, 0, 0x1000);

		u32 ARM9i_SRC = *(u32*)(TWL_HEAD+0x1C0);
		char* ARM9i_DST = (char*)*(u32*)(TWL_HEAD+0x1C8);
		u32 ARM9i_LEN = *(u32*)(TWL_HEAD+0x1CC);
		u32 ARM7i_SRC = *(u32*)(TWL_HEAD+0x1D0);
		char* ARM7i_DST = (char*)*(u32*)(TWL_HEAD+0x1D8);
		u32 ARM7i_LEN = *(u32*)(TWL_HEAD+0x1DC);

		if (ARM9i_LEN)
			fileRead(ARM9i_DST, fileCluster, ARM9i_SRC, ARM9i_LEN);
		if (ARM7i_LEN)
			fileRead(ARM7i_DST, fileCluster, ARM7i_SRC, ARM7i_LEN);
	}
}

/* Native test runs entirely in the existing ARM7 VRAM loader after
 * Slot-1 ownership is transferred. No filesystem or XMenu code runs here. */
static bool retail_card_transfer(const u8 frame[8], u32 timing, u32 *dst, unsigned words)
{
    enum { WAIT = 1 << 21 };
    unsigned budget = WAIT;
    while (REG_ROMCTRL & CARD_BUSY)
        if (!--budget) return false;
    cardWriteCommand(frame);
    REG_ROMCTRL = timing;
    for (unsigned i = 0; i < words; ++i) {
        budget = WAIT;
        while (!(REG_ROMCTRL & CARD_DATA_READY))
            if (!(REG_ROMCTRL & CARD_BUSY) || !--budget) return false;
        dst[i] = REG_CARD_DATA_RD;
    }
    budget = WAIT;
    while (REG_ROMCTRL & CARD_BUSY)
        if (!--budget) return false;
    return true;
}

#include "retail_map.h"
enum { NAND_PAGE = 0x800 };
// Keep both the packed table and its input buffer off the ARM7 stack.
static struct retail_map retail_map __attribute__((section(".retail_scratch")));
static uint32_t map_sector[128] __attribute__((section(".retail_scratch")));

static bool nand_word(u8 command, u8 subcommand, u8 arg, u32 *reply)
{
    const u8 frame[8] = {0, 0, 0, 0, 0, arg, subcommand, command};
    return retail_card_transfer(frame, 0xa7000000, reply, 1);
}

static bool nand_address(u8 command, u32 address, u8 high)
{
    const u8 frame[8] = {0, high, (u8)(address >> 24), (u8)(address >> 16),
                         (u8)(address >> 8), (u8)address, command, 0xd1};
    u32 reply;
    return retail_card_transfer(frame, 0xb7000001, &reply, 1);
}

static bool nand_select_page(u32 address, u32 spare[16])
{
    u32 reply;
    const u32 row = (address << 5) | 0x800;
    if (!nand_word(0xd1, 0x61, 0x00, &reply) || !nand_address(0x55, row, address >> 27) ||
        !nand_word(0xd1, 0x61, 0x30, &reply))
        return false;
    for (unsigned i = 0; i < 8192; ++i) {
        // C2 retains the preceding D1 command's other bytes.
        const u8 frame[8] = {0, 0, 0, 0, 0, 0x30, 0x61, 0xc2};
        if (!retail_card_transfer(frame, 0xa7000000, &reply, 1)) return false;
        if ((reply & 0x80808080u) == 0x80808080u) {
            const u8 read[8] = {0, 0, 0, 0, 0, 0x30, 0, 0xd0};
            for (unsigned word = 0; word < 16; ++word)
                if (!retail_card_transfer(read, 0xa7000000, &spare[word], 1)) return false;
            return true;
        }
    }
    return false;
}

static bool nand_read_sector(unsigned sector, u32 data[128])
{
    u32 reply;
    const u8 frame[8] = {0, 0, 0, 0, 0, 0xe0, 0, 0xd0};
    return nand_word(0xd1, 0x61, 0x05, &reply) && nand_address(0x52, sector * 512, 0) &&
           nand_word(0xd1, 0x61, 0xe0, &reply) &&
           retail_card_transfer(frame, 0xa1000000, data, 128);
}

static bool load_retail_map(u32 slot)
{
    u32 spare[16];
    // Stock ARM7 reads the entire 64 KiB table from the published slot.
    for (unsigned at = 0; at < RETAIL_MAP_BYTES; at += NAND_PAGE) {
        if (!nand_select_page(slot + at, spare)) return false;
        for (unsigned sector = 0; sector < 4; ++sector) {
            if (!nand_read_sector(sector, map_sector)) return false;
            retail_map_sector(&retail_map, at / 4 + sector * 128, map_sector);
        }
    }
    return true;
}

static void correct_retail_sector(u32 data[128], const u8 *stored)
{
    u8 ecc[3];
    nrio_calculate_sector_ecc(data, ecc);
    const unsigned lo = stored[0] ^ ecc[0], hi = stored[1] ^ ecc[1], bit = stored[2] ^ ecc[2];
    if (((lo ^ (lo >> 1)) & 0x55) == 0x55 && ((hi ^ (hi >> 1)) & 0x55) == 0x55 &&
        ((bit ^ (bit >> 1)) & 0x55) == 0x55) {
        const unsigned index = (hi & 0x80) | ((hi & 0x20) << 1) | ((hi & 8) << 2) |
            ((hi & 2) << 3) | ((lo & 0x80) >> 4) | ((lo & 0x20) >> 3) |
            ((lo & 8) >> 2) | ((lo & 2) >> 1) | ((bit & 2) << 7);
        ((u8 *)data)[index] ^= 1u << (((bit & 0x80) >> 5) | ((bit & 0x20) >> 4) | ((bit & 8) >> 3));
    }
}

static bool retail_read(u32 source, u8 *out, unsigned length)
{
    u32 sector[128], spare[16];
    while (length) {
        const unsigned at = source & 511;
        const u32 chunk = retail_map_address(&retail_map, source / MAP_CHUNK);
        if (chunk < 0x400000 || (chunk & (MAP_CHUNK - 1))) return false;
        const u32 physical = chunk + (source & (MAP_CHUNK - 1));
        const u32 page = physical & ~(NAND_PAGE - 1);
        // XMenu reissues the page and spare read for each 512-byte
        // executable sector, even when adjacent sectors share a page.
        if (!nand_select_page(page, spare)) return false;
        const unsigned column = (physical >> 9) & 3;
        if (!nand_read_sector(column, sector)) return false;
        correct_retail_sector(sector, (const u8 *)spare + column * 16 + 8);
        unsigned count = 512 - at;
        if (count > length) count = length;
        const u8 *data = (const u8 *)sector + at;
        for (unsigned i = 0; i < count; ++i) *out++ = data[i];
        source += count;
        length -= count;
    }
    return true;
}

// Activate after the ordinary FAT loader's final card read. A DLDI
// startup or FAT transfer after activation could change the cart state.
static bool activate_homebrew_b7(u32 slot, u32 cluster)
{
    if (slot < 0x300000 || slot >= 0x400000 || (slot & 0x1ffff)) return false;
    u32 expected[128], actual[128], reply;
    const u32 offset = 0x8000;
    if (fileRead((char *)expected, cluster, offset, sizeof(expected)) != sizeof(expected))
        return false;
    const u32 select[] = {0x07000000, 0x08000000 | slot, 0x09000000, 0x0fb40000};
    for (unsigned i = 0; i < sizeof(select) / sizeof(*select); ++i) {
        const u32 word = select[i];
        const u8 frame[8] = {0, 0, 0, word, word >> 8, word >> 16, word >> 24, 0xc1};
        if (!retail_card_transfer(frame, 0xaf000000, &reply, 1)) return false;
    }
    const u8 read[8] = {0, 0, 0, offset & 0xff, offset >> 8, offset >> 16, offset >> 24, 0xb7};
    if (!retail_card_transfer(read, XULU_B7_TIMING, actual, 128)) return false;
    for (unsigned i = 0; i < 128; ++i)
        if (actual[i] != expected[i]) return false;
    return true;
}

static void install_ds_header(u32 *header, u32 entry, u32 chipId)
{
    const u16 headerCRC = header[0x15c / 4] >> 16;
    const u16 secureCRC = header[0x6c / 4];
    *(vu32 *)0x02fff800 = *(vu32 *)0x02fff804 = chipId;
    *(vu16 *)0x02fff808 = headerCRC;
    *(vu16 *)0x02fff80a = secureCRC;
    *(vu16 *)0x02fff850 = 0x5835;
    *(vu32 *)0x02fffc00 = *(vu32 *)0x02fffc04 = chipId;
    *(vu16 *)0x02fffc08 = headerCRC;
    *(vu16 *)0x02fffc0a = secureCRC;
    *(vu16 *)0x02fffc10 = 0x5835;
    *(vu8 *)0x02fff81f = *(vu8 *)0x02fffc1f = 0;
    *(vu16 *)0x02fffc40 = 1;
    TEMP_ARM9_START_ADDRESS = entry;
    header[0x24 / 4] = 0;
    header[0x60 / 4] = XULU_B7_TIMING;
    for (unsigned i = 0; i < XULU_BOOT_HEADER_BYTES / 4; ++i)
        ((vu32 *)NDS_HEAD)[i] = header[i];
    if (dsiMode == XULU_NATIVE_DS_FROM_DSI) {
        // NTR software also consults the original 4 MiB boot-info
        // mirror, which is a separate address in DSi mode.
        copyLoop((u32 *)0x027ff800, (const u32 *)0x02fff800, 0x54);
        copyLoop((u32 *)0x027ffc00, (const u32 *)0x02fffc00, 0x100);
        copyLoop((u32 *)0x027ffe00, header, XULU_BOOT_HEADER_BYTES);
        *(vu32 *)0x027ffe24 = entry;
    }
}

#ifndef XULU_AR_LOADER
static void install_twl_header(const struct xulu_twl_staging *stage, u32 entry)
{
    copyLoop((u32 *)TWL_HEAD, (const u32 *)stage->header, sizeof(stage->header));
    copyLoop((u32 *)NDS_HEAD, (const u32 *)stage->header, XULU_BOOT_HEADER_BYTES);
    copyLoop((u32 *)0x02fffa80, (const u32 *)stage->header, 0x160);
    *(vu32 *)(TWL_HEAD + 0x60) = XULU_B7_TIMING;
    *(vu32 *)(NDS_HEAD + 0x60) = XULU_B7_TIMING;
    *(vu32 *)(0x02fffa80 + 0x60) = XULU_B7_TIMING;
    *(vu32 *)(NDS_HEAD + 0x24) = 0;
    u32 chipId=xulu_nand_id(stage->header);
    if (!chipId)chipId=0xfc2;
    *(vu32 *)0x02fff800 = *(vu32 *)0x02fff804 = chipId;
    *(vu32 *)0x02fffc00 = *(vu32 *)0x02fffc04 = chipId;
    *(vu16 *)0x02fff808 = *(vu16 *)0x02fffc08 = stage->header[0x15e] | stage->header[0x15f] << 8;
    *(vu16 *)0x02fff80a = *(vu16 *)0x02fffc0a = stage->header[0x6c] | stage->header[0x6d] << 8;
    *(vu16 *)0x02fff850 = *(vu16 *)0x02fffc10 = 0x5835;
    *(vu16 *)0x02fffc40 = 1; // Boot indicator: Slot-1.
    TEMP_ARM9_START_ADDRESS = entry;
}

static unsigned load_ds_homebrew(bool enhanced)
{
    struct xulu_twl_staging *s = (struct xulu_twl_staging *)XULU_TWL_STAGE_BASE;
    struct xulu_twl_segment images[4];
    if (s->magic != XULU_DS_HOMEBREW_MAGIC || s->size != retailSize ||
        xulu_twl_checksum(s->header, enhanced ? sizeof(s->header) : 0x160) != retailHeaderHash ||
        !(enhanced ? xulu_twl_homebrew_layout(s, images) : xulu_ds_homebrew_layout(s, images)) ||
        !s->sample_offset || s->sample_offset > sizeof(s->raw_sample) ||
        s->raw_sample[s->sample_offset-1]) return 0x12;
    for (unsigned i = 0; i < (enhanced ? 4u : 2u); ++i) {
        const struct xulu_twl_segment *img = &images[i];
        if ((img->length & 3) ||
            xulu_twl_checksum((const u8 *)img->staging, img->length) != s->hashes[i])
            return 0x13;
        copyLoop((u32 *)img->target, (const u32 *)img->staging, img->length);
    }
#if XULU_NTR_SECURE
    xulu_decrypt_secure_area((u8 *)images[0].target, images[0].length, s->header);
#endif
    if (enhanced) install_twl_header(s, images[0].entry);
    else install_ds_header((u32 *)s->header, images[0].entry, 0xfc2);
    // Reserved space above both executables, below the ARM9 transition stub.
    char *cmd = (char *)(enhanced ? 0x02ff4000 : 0x023f4000);
    copyLoop((u32 *)cmd, (const u32 *)s->raw_sample, s->sample_offset);
    __system_argv->argvMagic = ARGV_MAGIC;
    __system_argv->commandLine = cmd;
    __system_argv->length = s->sample_offset;
    clear_words(XULU_TWL_STAGE_BASE, XULU_TWL_STAGE_END);
    return 0;
}

#endif

static bool install_dual(u32 id)
{
        volatile u32 *site=(volatile u32 *)0x02004980;
        const struct dual_profile *p=dual_lookup(id);
        u32 upper=*(volatile u32*)(AR_STAGE+0xf00);
        if (!p || *site!=p->call || upper<0x300000 || upper>=0x400000 ||
            (upper&0x1ffff) || upper==retailSlot) return false;
        copyLoop((u32*)DUAL_BOOT,(const u32*)AR_STAGE,0xf00);
        clear_words(DUAL_BOOT+0xf00,DUAL_BOOT+0x1000);
        *(volatile u32*)(DUAL_BOOT+0xf00)=p->hook;
        *(volatile u32*)(DUAL_BOOT+0xf04)=retailSlot;
        *(volatile u32*)(DUAL_BOOT+0xf08)=upper;
        *(volatile u32*)(DUAL_BOOT+0x6c)=0x02004988+((*site&0xffffff)<<2);
        *site=0xeb000000u|((DUAL_BOOT-0x02004988u)>>2);
        return true;
}

static unsigned load_native_retail(void)
{
    u32 header[128], reply;
    struct retail_segment images[2];
    ARM9_START_FLAG = 0x21;
    if (retailSlot < 0x300000 || retailSlot >= 0x400000 || (retailSlot & 0x1ffff)) return 0x11;
#ifdef XULU_AR_LOADER
    const u32 maxSize=0x20000000;
#else
    const u32 maxSize=0x10000000;
#endif
    if (retailSize < 512 || retailSize > maxSize || !load_retail_map(retailSlot)) return 0x11;
    const u8 open[8] = {0, 0, 0, 0, 0, 0xb4, 0x0f, 0xc1};
    if (!retail_card_transfer(open, 0xaf000000, &reply, 1)) return 0x11;
    ARM9_START_FLAG = 0x22;
    if (!retail_read(0, (u8 *)header, 512)) return 0x12;
    u32 chipId=0xfc2;
    if(header[0x94/4]>>16) {
        // Refuse an SRAM-only controller. The lab's mapped NAND device
        // reports its backup capability through the normal ID read.
        const u8 id[8]={0,0,0,0,0,0,0,0xb8};
        if(!retail_card_transfer(id,0xaf000000,&chipId,1) || !chipId || chipId!=xulu_nand_id((const u8*)header))
            return 0x11;
    }

    // Compare the physical header with the file verified in the browser
    // before copying any game data to its executable addresses.
    const u8 *bytes = (const u8 *)header;
    u32 hash = 2166136261u;
    for (unsigned i = 0; i < 0x160; ++i) hash = (hash ^ bytes[i]) * 16777619u;
    if (hash != retailHeaderHash ||
        !retail_boot_layout(header, retailSize, images)) return 0x12;
    ARM9_START_FLAG = 0x23;
    for (unsigned i = 0; i < 2; ++i)
        if (!retail_read(images[i].source, (u8 *)images[i].destination, images[i].length))
            return 0x13;
#if XULU_NTR_SECURE
    xulu_decrypt_secure_area((u8 *)images[0].destination, images[0].length, (const u8 *)header);
#endif

#ifdef XULU_AR_LOADER
    const bool dual=retailSize>0x10000000;
    u32 codes=0;
    if (dual) {
        if (!install_dual(header[3]))return 0x13;
        codes=*(volatile u32*)(AR_STAGE+0xf04);
    }
    if (!dual || codes) {
        const u32 stage=AR_STAGE+(dual?DUAL_AR_STAGE:0);
        const struct ar_list *list=(const struct ar_list *)(stage+AR_OFFSET);
        if (images[1].destination!=0x02380000 || list->site<4 || list->site>=512 ||
            (list->site&3) || list->site+4>images[1].length) return 0x13;
        u32 *literal=(u32 *)(images[1].destination+list->site);
        if (literal[-1]!=0x0380fffc || *literal!=list->original) return 0x13;
        if (!list->count || list->count>AR_LINES) return 0x13;
        if (dual) {
            // Reserve the top page before the SDK5 heap clear. Both
            // possible arena ceilings must leave the IRQ engine intact.
            u32 *arm=(u32*)images[1].destination;
            if (codes!=list->count || list->site!=0x178 || images[1].length!=0x28f84 ||
                arm[0x6164/4]!=0x159f004c || arm[0x6168/4]!=0x059f004c ||
                arm[0x61b8/4]!=0x02ffc000 || arm[0x61bc/4]!=0x02fff000 ||
                arm[0x622c/4]!=0x02ff9e04) return 0x13;
            arm[0x61b8/4]=arm[0x61bc/4]=AR_BASE+0xc00000;
        }
        copyLoop((u32 *)AR_BASE,(const u32 *)stage,AR_OFFSET+sizeof(*list));
        if (dual) {
            struct ar_list *installed=(struct ar_list *)(AR_BASE+AR_OFFSET);
            installed->site=dual_lookup(header[3])->hook;
        }
        *literal=AR_BASE;
    }
#endif
    // In DS mode the libnds transfer region aliases the SDK's cached
    // cart header at 027ff000. Button state at +0x0c looks like a game
    // code. Release the cache so the game can populate it from NDS_HEAD.
    // DSi-hosted DS launches already clear the low RAM mirror at reset.
    if (!dsiMode) clear_words(0x02fff000, 0x02fff160);
    install_ds_header(header, images[0].entry, chipId);
    return 0;
}

#ifndef XULU_AR_LOADER
// Verify the prepared DSi stage and fetch a late ROM sector through the
// selected B7 map on ARM7 before either CPU enters the game.
static bool select_twl_bank(u32 slot)
{
    u32 reply;
    const u8 commands[4][8]={
        {0,0,0,0,0,0,7,0xc1},
        {0,0,0,(u8)slot,(u8)(slot>>8),(u8)(slot>>16),8,0xc1},
        {0,0,0,0,0,0,9,0xc1},
        {0,0,0,0,0,0xb4,0x0f,0xc1}
    };
    for (unsigned i=0;i<4;i++)
        if(!retail_card_transfer(commands[i],0xaf000000,&reply,1))return false;
    return true;
}

static unsigned load_native_twl(void)
{
    const unsigned count = 4;
    const struct xulu_twl_staging *stage = (const struct xulu_twl_staging *)XULU_TWL_STAGE_BASE;
    struct xulu_twl_segment images[4];
    if (stage->magic != XULU_TWL_NATIVE_MAGIC || stage->size != retailSize ||
        xulu_twl_checksum(stage->header, 0x160) != retailHeaderHash ||
        !xulu_twl_layout(stage, images, true) || stage->sample_offset < 0x8000 ||
        stage->sample_offset != (images[2].offset & ~511u) ||
        stage->sample_offset > stage->size - 512)
        return 0x12;

    if (retailSlot < 0x300000 || retailSlot >= 0x400000 || (retailSlot & 0x1ffff))
        return 0x11;
    u32 reply;
    const u8 open[8] = {0, 0, 0, 0, 0, 0xb4, 0x0f, 0xc1};
    if (!retail_card_transfer(open, 0xaf000000, &reply, 1)) return 0x11;
    const bool dual=stage->size>0x10000000 && retailSlot!=XULU_DS_HOMEBREW_SLOT;
    u32 offset=stage->sample_offset;
    bool high=dual && offset>=0x10000000;
    if (dual) {
        u32 upper=*(volatile u32*)(AR_STAGE+0xf00);
        if (stage->size>0x20000000 || stage->header[18]!=2 ||
            !dual_lookup(xulu_twl_word(stage->header+12)) ||
            upper<0x300000 || upper>=0x400000 || (upper&0x1ffff) || upper==retailSlot ||
            images[0].target!=0x02004000 || images[0].length<0x984) return 0x12;
        for(unsigned i=0;i<count;i++)
            if(images[i].target<DUAL_BOOT+0x1000 && images[i].target+images[i].length>DUAL_BOOT)return 0x12;
        if (high) {
            offset-=0x10000000;
            if(offset<0x8000)offset+=0xfff8000;
            else if(offset>=0xfff8000)offset=0xfff4000+(offset&0x3fff);
            if (!select_twl_bank(upper)) return 0x11;
        }
    }
    const u8 read[8] = {0, 0, 0, offset, offset >> 8, offset >> 16, offset >> 24, 0xb7};
    u32 sample[128];
    bool received=retail_card_transfer(read, XULU_B7_TIMING, sample, 128);
    if (high && !select_twl_bank(retailSlot)) return 0x11;
    if (!received) return 0x11;
    const u8 *raw = (const u8 *)sample;
    for (unsigned i = 0; i < sizeof(stage->raw_sample); ++i)
        if (raw[i] != stage->raw_sample[i]) return 0x11;

    for (unsigned i = 0; i < count; ++i)
        if (xulu_twl_checksum((const u8 *)images[i].staging, images[i].length) != stage->hashes[i])
            return 0x13;

    for (unsigned i = 0; i < count; ++i) {
        const struct xulu_twl_segment *image = &images[i];
        const u32 full_words = image->length & ~3u;
        if (full_words) copyLoop((u32 *)image->target, (const u32 *)image->staging, full_words);
        for (u32 byte = full_words; byte < image->length; ++byte)
            ((u8 *)image->target)[byte] = ((const u8 *)image->staging)[byte];
    }
#if XULU_NTR_SECURE
    xulu_decrypt_secure_area((u8 *)images[0].target, images[0].length, stage->header);
#endif

    if (dual && !install_dual(xulu_twl_word(stage->header+12)))return 0x13;
    install_twl_header(stage, images[0].entry);
    clear_words(XULU_TWL_STAGE_BASE, XULU_TWL_STAGE_END);
    return 0;
}
#endif

/*-------------------------------------------------------------------------
startBinary_ARM7
Jumps to the ARM7 NDS binary in sync with the display and ARM9
Written by Darkain.
Modified by Chishm:
 * Removed MultiNDS specific stuff
--------------------------------------------------------------------------*/
void startBinary_ARM7 (void) {
	REG_IME=0;
	while(REG_VCOUNT!=191);
	while(REG_VCOUNT==191);
	// copy NDS ARM9 start address into the header, starting ARM9
	*((vu32*)0x02FFFE24) = TEMP_ARM9_START_ADDRESS;
    if (dsiMode == XULU_NATIVE_DS_FROM_DSI) {
        *(vu32 *)(DS_HEAD + 0x24) = *(const vu32 *)0x023FFFF4;
	}
	
	bool isXmenu = false;
	
	switch (*((vu16*)0x02FFFF5E)) {
		case 0xF63D: { isXmenu = true; }break;
		case 0x0695: { isXmenu = true; }break;
		case 0xE4C4: { isXmenu = true; }break;
		case 0x918C: { isXmenu = true; }break;
	}
	
	if (isXmenu) {
		*((vu8*)0x02FFFF70) = 0x91; // Special flag in ram xmenu checks. If not == 0x91 it will throw "Need udisk 1.45" error
		
		/* // 64/512kbit? // set before booting xmenu as well?
		cardParamCommand (0xC1, 0x0B6B0000, 0xAF000000, NULL, 0);
		cardParamCommand (0xC1, 0x0C200000, 0xAF000000, NULL, 0);
		
		// Set save type to 2Mbit?
		cardParamCommand (0xC1, 0x0B740000, CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(7) | BIT(17), NULL, 0);
		cardParamCommand (0xC1, 0x0C330000, CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(7) | BIT(17), NULL, 0);
		
		// 4kbit?
		cardParamCommand (0xC1, 0x0B600000, CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(7) | BIT(17), NULL, 0);
		cardParamCommand (0xC1, 0x0C000000, CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(7) | BIT(17), NULL, 0);*/
		
	}
	
    const bool ds_from_dsi = dsiMode == XULU_NATIVE_DS_FROM_DSI;
    if (ds_from_dsi) DS_START_FLAG = 1;
    else ARM9_START_FLAG = 1;
	// Start ARM7
	VoidFn arm7code = *(VoidFn *)(ds_from_dsi ? DS_HEAD + 0x34 : NDS_HEAD + 0x34);
	arm7code();
}
#ifndef NO_SDMMC
int sdmmc_sd_readsectors(u32 sector_no, u32 numsectors, void *out);
//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
// Main function
bool sdmmc_inserted() { return true; }

bool sdmmc_startup() {
	sdmmc_controller_init(true);
	return sdmmc_sdcard_init() == 0;
}

bool sdmmc_readsectors(u32 sector_no, u32 numsectors, void *out) {
	return sdmmc_sdcard_readsectors(sector_no, numsectors, out) == 0;
}
#endif
void mpu_reset();
void mpu_reset_end();
void startDsFromTwl_ARM9(void);
void startTwl_ARM9(void);
void startTwl_ARM9_end(void);

int main (void) {
#ifdef NO_DLDI
	dsiSD = true;
	dsiMode = true;
#endif
#ifndef NO_SDMMC
	if (dsiSD && dsiMode) {
		_io_dldi.fn_readSectors = sdmmc_readsectors;
		_io_dldi.fn_isInserted = sdmmc_inserted;
		_io_dldi.fn_startup = sdmmc_startup;
	}
#endif
	u32 fileCluster = storedFileCluster;
	// Init card
	if (!retailSlot) {
		if(!FAT_InitFiles(initDisc))return -1;
		if ((fileCluster < CLUSTER_FIRST) || (fileCluster >= CLUSTER_EOF))fileCluster = getBootFileCluster(bootName);
		if (fileCluster == CLUSTER_FREE)return -1;
	}

    if (retailSlot && dsiMode) {
        const bool ds_from_dsi = dsiMode == XULU_NATIVE_DS_FROM_DSI;
        const u32 stub = ds_from_dsi ? DS_TEMP_MEM : TEMP_MEM;
        const u32 *code = ds_from_dsi ? (const u32 *)startDsFromTwl_ARM9 : (const u32 *)startTwl_ARM9;
        resetMemory_ARM7(true);
        copyLoop((u32 *)stub, code, (uintptr_t)startTwl_ARM9_end - (uintptr_t)code);
        ARM9_START_FLAG = 0xff;
        *(vu32 *)0x02FFFE24 = stub;
        while (ARM9_START_FLAG != 0);
        if (ds_from_dsi) {
            clear_words(0x037f8000, 0x03800000);
            if (retailSlot != XULU_DS_HOMEBREW_SLOT)
                clear_words(XULU_TWL_STAGE_BASE, XULU_TWL_STAGE_END);
        }
        // XMenu hands ARM7 the selected NAND map for both DS binaries.
#ifdef XULU_AR_LOADER
        // ARM9 selects this loader only for DS retail games with cheats.
        const unsigned error = ds_from_dsi ? load_native_retail() : 0x12;
#else
        const unsigned error = retailSlot == XULU_DS_HOMEBREW_SLOT ? load_ds_homebrew(!ds_from_dsi) :
            !ds_from_dsi ? load_native_twl() : load_native_retail();
#endif
        if (!error) {
            if (ds_from_dsi) {
                prepare_dsi_nds_peripherals();
                // Put the records backing the DS mirrors in the first
                // 4 MiB before ARM9 changes the physical RAM mapping.
                copyLoop((u32 *)0x023ff800, (const u32 *)0x02fff800, 0x800);
                DS_START_FLAG = 0xff;
                ARM9_START_FLAG = DS_RAM_REQUEST;
                while (DS_START_FLAG != 0);

                REG_IPC_SYNC = 0;
                REG_IPC_FIFO_CR = IPC_FIFO_ENABLE | IPC_FIFO_SEND_CLEAR;
                REG_IPC_FIFO_CR = 0;
                REG_AUXIE = 0;
                REG_AUXIF = ~0;

                // Both CPUs are outside BIOS with interrupts disabled.
                // Select the DS BIOS only when the DSi host allows it.
                if (REG_SCFG_EXT & BIT(31)) REG_SCFG_ROM |= BIT(1) | BIT(9);
            }
            startBinary_ARM7();
        }
        ARM9_START_FLAG = error;
        for (;;);
    }

	// ARM9 clears its memory part 2
	// copy ARM9 function to RAM, and make the ARM9 jump to it
	copyLoop((void*)TEMP_MEM, (void*)resetMemory2_ARM9, resetMemory2_ARM9_size);
	(*(vu32*)0x02FFFE24) = (u32)TEMP_MEM;	// Make ARM9 jump to the function
	// Wait until the ARM9 has completed its task
	while ((*(vu32*)0x02FFFE24) == (u32)TEMP_MEM);

	// ARM9 sets up mpu
	// copy ARM9 function to RAM, and make the ARM9 jump to it
	copyLoop((void*)TEMP_MEM, (void*)mpu_reset, mpu_reset_end - mpu_reset);
	(*(vu32*)0x02FFFE24) = (u32)TEMP_MEM;	// Make ARM9 jump to the function
	// Wait until the ARM9 has completed its task
	while ((*(vu32*)0x02FFFE24) == (u32)TEMP_MEM);

	// Get ARM7 to clear RAM
	resetMemory_ARM7(false);

	// ARM9 enters a wait loop
	// copy ARM9 function to RAM, and make the ARM9 jump to it
	copyLoop((void*)TEMP_MEM, (void*)startBinary_ARM9, startBinary_ARM9_size);
	if (retailSlot || homebrewB7Slot) ARM9_START_FLAG = 0xff;
	(*(vu32*)0x02FFFE24) = (u32)TEMP_MEM;	// Make ARM9 jump to the function

	if (retailSlot) {
		while (ARM9_START_FLAG != 0);
		unsigned error = load_native_retail();
		if (!error) {
			// Keep the handoff timing that passed on hardware, without
			// displaying the completed-load marker.
			for (unsigned i = 0; i < 18; ++i) {
				while (REG_VCOUNT != 191);
				while (REG_VCOUNT == 191);
			}
			startBinary_ARM7();
		}
		ARM9_START_FLAG = error;
		for (;;);
	}

	// Load the NDS file
	loadBinary_ARM7(fileCluster);

#ifndef NO_DLDI
	// Patch with DLDI if desired
	if (wantToPatchDLDI) {
		dldiPatchBinary ((u8*)((u32*)NDS_HEAD)[0x0A], ((u32*)NDS_HEAD)[0x0B]);
	}
#endif

#ifndef NO_SDMMC
	if (dsiSD && dsiMode) {
		sdmmc_controller_init(true);
		*(vu16*)(SDMMC_BASE + REG_SDDATACTL32) &= 0xFFFDu;
		*(vu16*)(SDMMC_BASE + REG_SDDATACTL) &= 0xFFDDu;
		*(vu16*)(SDMMC_BASE + REG_SDBLKLEN32) = 0;
	}
#endif
	// Pass command line arguments to loaded program
	passArgs_ARM7();

    if (homebrewB7Slot) {
        while (ARM9_START_FLAG != 0);
        if (!activate_homebrew_b7(homebrewB7Slot, fileCluster)) {
            ARM9_START_FLAG = 0x11;
            for (;;);
        }
    }
	
		
	startBinary_ARM7();

	return 0;
}

