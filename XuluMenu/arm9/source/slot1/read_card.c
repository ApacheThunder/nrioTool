/* Adapted from nrioTool for standalone XuluMenu Slot-1 startup. */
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

#include "read_card.h"
#include "ndsheaderbanner.h"
#include <stdlib.h>

#include <nds.h>
#include <nds/arm9/cache.h>
#include <nds/dma.h>
#include <nds/card.h>
#include <string.h>

#include "encryption.h"


enum {
    CARD_INIT_HEADER_CRC = 0x16,
    CARD_INIT_ROM_READ = 0x17,
    CARD_INIT_NOT_NCARD = 0x19,
    CARD_NDS_HEADER_SIZE = 0x200,
    CARD_SECURE_AREA_SIZE = 0x4000,
};

static bool card_present(void)
{
    return !(REG_SCFG_MC & 1u);
}

static u32 secureArea[CARD_SECURE_AREA_SIZE / sizeof(u32)];

static const u8 cardSeedBytes[] = {0xE8, 0x4D, 0x5A, 0xB1, 0x17, 0x8F, 0x99, 0xD5};

static u32 getRandomNumber(void) { return rand(); }


//---------------------------------------------------------------------------------
static struct {
	unsigned int iii;
	unsigned int jjj;
	unsigned int kkkkk;
	unsigned int llll;
	unsigned int mmm;
	unsigned int nnn;
} key1data;


static void initKey1Encryption(u8 *cmdData) {
	key1data.iii = getRandomNumber() & 0x00000fff;
	key1data.jjj = getRandomNumber() & 0x00000fff;
	key1data.kkkkk = getRandomNumber() & 0x000fffff;
	key1data.llll = getRandomNumber() & 0x0000ffff;
	key1data.mmm = getRandomNumber() & 0x00000fff;
	key1data.nnn = getRandomNumber() & 0x00000fff;

    cmdData[7] = CARD_CMD_ACTIVATE_BF;

	cmdData[6] = (u8) (key1data.iii >> 4);
	cmdData[5] = (u8) ((key1data.iii << 4) | (key1data.jjj >> 8));
	cmdData[4] = (u8) key1data.jjj;
	cmdData[3] = (u8) (key1data.kkkkk >> 16);
	cmdData[2] = (u8) (key1data.kkkkk >> 8);
	cmdData[1] = (u8) key1data.kkkkk;
	cmdData[0] = (u8) getRandomNumber();
}

// Note: cmdData must be aligned on a word boundary
static void createEncryptedCommand (u8 command, u8* cmdData, u32 block)
{
	unsigned long iii, jjj;

	if (command != CARD_CMD_SECURE_READ) {
		block = key1data.llll;
	}

	if (command == CARD_CMD_ACTIVATE_SEC) {
		iii = key1data.mmm;
		jjj = key1data.nnn;
	} else {
		iii = key1data.iii;
		jjj = key1data.jjj;
	}

	cmdData[7] = (u8) (command | (block >> 12));
	cmdData[6] = (u8) (block >> 4);
	cmdData[5] = (u8) ((block << 4) | (iii >> 8));
	cmdData[4] = (u8) iii;
	cmdData[3] = (u8) (jjj >> 4);
	cmdData[2] = (u8) ((jjj << 4) | (key1data.kkkkk >> 16));
	cmdData[1] = (u8) (key1data.kkkkk >> 8);
	cmdData[0] = (u8) key1data.kkkkk;

	crypt_64bit_up ((u32*)cmdData);

	key1data.kkkkk += 1;
}

static void cardDelay (u16 readTimeout) {
	/* Using a while loop to check the timeout,
	   so we have to wait until one before overflow.
	   This also requires an extra 1 for the timer data.
	   See GBATek for the normal formula used for card timeout.
	*/
	TIMER_DATA(0) = 0 - (((readTimeout & 0x3FFF) + 3));
	TIMER_CR(0)   = TIMER_DIV_256 | TIMER_ENABLE;
	while (TIMER_DATA(0) != 0xFFFF);

	// Clear out the timer registers
	TIMER_CR(0)   = 0;
	TIMER_DATA(0) = 0;
}

/* The diagnostic path must not hang on an incomplete ROM transfer. */
#define NRIO_ROM_POLL_LIMIT 2000000u

static bool waitRomIdle(void)
{
    for (unsigned i = 0; REG_ROMCTRL & CARD_BUSY; ++i) {
        if (i == NRIO_ROM_POLL_LIMIT) {
            REG_ROMCTRL = CARD_nRESET;
            return false;
        }
    }
    return true;
}

static bool dumpTransfer(u32 flags, u32 *dest, u32 words, const u8 command[8])
{
    if (!waitRomIdle()) return false;
    cardWriteCommand(command);
    REG_ROMCTRL = flags & ~CARD_WR;
    u32 transferred = 0;
    for (unsigned i = 0; i < NRIO_ROM_POLL_LIMIT; ++i) {
        const u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) {
            const u32 data = REG_CARD_DATA_RD;
            if (dest && transferred < words) dest[transferred] = data;
            ++transferred;
        }
        if (!(status & CARD_BUSY)) return !dest || transferred == words;
    }
    REG_ROMCTRL = CARD_nRESET;
    return false;
}

static bool dumpParam(u8 command, u32 address, u32 flags, u32 *dest, u32 words)
{
    const u8 wire[8] = {0, 0, 0, address, address >> 8, address >> 16, address >> 24, command};
    return dumpTransfer(flags, dest, words, wire);
}

/* A corrupt header can stall the normal retail handshake. Bound every
   init transfer so the app can still reach the NAND recovery menu. */
#define INIT_TRANSFER(flags, dest, length, cmd) do {                         \
    if (!card_present() || !dumpTransfer(flags, dest,                  \
            (length) / sizeof(u32), cmd)) return CARD_INIT_ROM_READ;        \
} while (0)
#define INIT_PARAM(cmd, address, flags, dest, words) do {                    \
    if (!card_present() || !dumpParam(cmd, address, flags, dest, words)) \
        return CARD_INIT_ROM_READ;                                          \
} while (0)

/* Last init step reached. Kept separate from return codes for diagnostics. */
static const char *init_stage = "not run";
const char *xulu_slot1_startup_stage(void) { return init_stage; }

u32 xulu_slot1_enter_data_mode(u32 *setup_word)
{
    static sNDSHeaderExt header;
    sNDSHeaderExt *ndsHeader = &header;

	init_stage = "card detection";
	if (!card_present()) return 1;
	u32 portFlagsKey1, portFlagsSecRead;

	int secureBlockNumber;
	int i;
	u8 cmdData[8] __attribute__ ((aligned));
	u32 gameCode;


#ifdef ARM7
    if (!(REG_EXMEMSTAT & ARM7_OWNS_CARD)) return 1;
#else
    sysSetCardOwner(BUS_OWNER_ARM9);
#endif
	REG_ROMCTRL=0;
	REG_AUXSPICNT=0;
#ifdef ARM7
    swiDelay(0x28e7e);
#else
    for (i = 0; i < 25; ++i) swiWaitForVBlank();
#endif
	REG_AUXSPICNTH = CARD_CR1_ENABLE | CARD_CR1_IRQ;
	REG_ROMCTRL=CARD_nRESET|CARD_SEC_SEED;
	if (!waitRomIdle()) return CARD_INIT_ROM_READ;
    INIT_PARAM(CARD_CMD_DUMMY, 0, CARD_ACTIVATE | CARD_nRESET | CARD_CLK_SLOW |
               CARD_BLK_SIZE(5) | CARD_DELAY2(0x18), NULL, 0);

    init_stage = "base header";
    for (unsigned attempt = 0; ; ++attempt) {
        INIT_PARAM(CARD_CMD_HEADER_READ, 0,
            CARD_ACTIVATE | CARD_nRESET | CARD_CLK_SLOW | CARD_BLK_SIZE(1) |
            CARD_DELAY1(0x1FFF) | CARD_DELAY2(0x3F),
            (u32 *)ndsHeader, CARD_NDS_HEADER_SIZE / sizeof(u32));
        if (ndsHeader->headerCRC16 == swiCRC16(0xFFFF, ndsHeader, 0x15E)) break;
        if (attempt == 2) return CARD_INIT_HEADER_CRC;
        swiWaitForVBlank();
    }
    if (memcmp(ndsHeader->gameCode, "DSGB", 4) || ndsHeader->unitCode != 0)
        return CARD_INIT_NOT_NCARD;
    memcpy(setup_word, ndsHeader->gameTitle + 8, sizeof(*setup_word));

    init_stage = "ROM chip ID";
    u32 iCardId;
    INIT_PARAM(CARD_CMD_HEADER_CHIPID, 0, CARD_CLK_SLOW | CARD_ACTIVATE |
               CARD_nRESET | CARD_BLK_SIZE(7), &iCardId, 1);
    if (!iCardId || iCardId == UINT32_MAX) return CARD_INIT_ROM_READ;

    const bool normalChip = (iCardId & BIT(31)) != 0;

	// Initialise blowfish encryption for KEY1 commands and decrypting the secure area
	memcpy(&gameCode, ndsHeader->gameCode, sizeof(gameCode));
	init_keycode(gameCode, 2, 8);

	// Port 40001A4h setting for KEY1 commands   (usually 001808F8h)
	portFlagsKey1 = CARD_ACTIVATE | CARD_nRESET | (ndsHeader->cardControl13 & (CARD_WR|CARD_CLK_SLOW)) |
		((ndsHeader->cardControlBF & (CARD_CLK_SLOW|CARD_DELAY1(0x1FFF))) + ((ndsHeader->cardControlBF & CARD_DELAY2(0x3F)) >> 16));

	// Adjust card transfer method depending on the most significant bit of the chip ID
	if (!normalChip)portFlagsKey1 |= CARD_SEC_LARGE;

	init_stage = "KEY1";
	// 3Ciiijjj xkkkkkxx - Activate KEY1 Encryption Mode
	initKey1Encryption(cmdData);
	INIT_TRANSFER((ndsHeader->cardControl13 & (CARD_WR|CARD_nRESET|CARD_CLK_SLOW)) | CARD_ACTIVATE, NULL, 0, cmdData);

	init_stage = "KEY2";
	// 4llllmmm nnnkkkkk - Activate KEY2 Encryption Mode
	createEncryptedCommand (CARD_CMD_ACTIVATE_SEC, cmdData, 0);

	if (normalChip) {
		INIT_TRANSFER(portFlagsKey1, NULL, 0, cmdData);
		cardDelay(ndsHeader->readTimeout);
	}
	INIT_TRANSFER(portFlagsKey1, NULL, 0, cmdData);

	// Set the KEY2 encryption registers
	REG_ROMCTRL = 0;
	REG_CARD_1B0 = cardSeedBytes[ndsHeader->deviceType & 0x07] | (key1data.nnn << 15) | (key1data.mmm << 27) | 0x6000;
	REG_CARD_1B4 = 0x879b9b05;
	REG_CARD_1B8 = key1data.mmm >> 5;
	REG_CARD_1BA = 0x5c;
	REG_ROMCTRL = CARD_nRESET | CARD_SEC_SEED | CARD_SEC_EN | CARD_SEC_DAT;

	// Update the DS card flags to suit KEY2 encryption
	portFlagsKey1 |= CARD_SEC_EN | CARD_SEC_DAT;

	init_stage = "secure chip ID";
	// 1lllliii jjjkkkkk - 2nd Get ROM Chip ID / Get KEY2 Stream
	createEncryptedCommand (CARD_CMD_SECURE_CHIPID, cmdData, 0);

	if (normalChip) {
		INIT_TRANSFER(portFlagsKey1, NULL, 0, cmdData);
		cardDelay(ndsHeader->readTimeout);
	}
	INIT_TRANSFER(portFlagsKey1 | CARD_BLK_SIZE(7), NULL, 0, cmdData);

	init_stage = "secure area";
	// 2bbbbiii jjjkkkkk - Get Secure Area Block
	portFlagsSecRead = (ndsHeader->cardControlBF & (CARD_CLK_SLOW|CARD_DELAY1(0x1FFF)|CARD_DELAY2(0x3F)))
		| CARD_ACTIVATE | CARD_nRESET | CARD_SEC_EN | CARD_SEC_DAT;

    int secureAreaOffset = 0;
	for (secureBlockNumber = 4; secureBlockNumber < 8; secureBlockNumber++) {
		createEncryptedCommand (CARD_CMD_SECURE_READ, cmdData, secureBlockNumber);

		if (normalChip) {
			INIT_TRANSFER(portFlagsSecRead, NULL, 0, cmdData);
			cardDelay(ndsHeader->readTimeout);
			for (i = 8; i > 0; i--) {
				INIT_TRANSFER(portFlagsSecRead | CARD_BLK_SIZE(1), secureArea + secureAreaOffset, 0x200, cmdData);
				secureAreaOffset += 0x200/sizeof(u32);
			}
		} else {
			INIT_TRANSFER(portFlagsSecRead | CARD_BLK_SIZE(4) | CARD_SEC_LARGE, secureArea + secureAreaOffset, 0x1000, cmdData);
			secureAreaOffset += 0x1000/sizeof(u32);
		}
	}

	init_stage = "data mode";
	// Alllliii jjjkkkkk - Enter Main Data Mode
	createEncryptedCommand (CARD_CMD_DATA_MODE, cmdData, 0);

	if (normalChip) {
		INIT_TRANSFER(portFlagsKey1, NULL, 0, cmdData);
		cardDelay(ndsHeader->readTimeout);
    }
	INIT_TRANSFER(portFlagsKey1, NULL, 0, cmdData);

    init_stage = "data mode ready";
    return 0;
}
