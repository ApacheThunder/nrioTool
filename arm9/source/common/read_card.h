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

#ifndef READ_CARD_H
#define READ_CARD_H

#include <nds/ndstypes.h>
#include <nds/memory.h>
#include <stdlib.h>

#include "ndsheaderbanner.h"

#define CARD_INIT_HEADER_CRC 0x16
#define CARD_INIT_ROM_READ 0x17
#define CARD_INIT_ROM_LAYOUT 0x18
#define CARD_INIT_NOT_NCARD 0x19
#define CARD_NDS_HEADER_SIZE (0x200)
#define CARD_SECURE_AREA_OFFSET (0x4000)
#define CARD_SECURE_AREA_SIZE (0x4000)
#define CARD_DATA_OFFSET (0x8000)
#define CARD_DATA_BLOCK_SIZE (0x200)
#define MODC_AREA_SIZE          0x4000

#ifdef __cplusplus
extern "C" {
#endif

extern u32 cardNandRomEnd;
extern u32 cardNandRwStart;

ITCM_CODE u32 cardInit (sNDSHeaderExt* ndsHeader, bool SkipSlotReset);

const char *cardInitLastStage(void);
u32 cardInitNCardHeader(u32 *cardType);
u32 cardInitNCardRecoveryTiming(u32 *cardType);
u32 cardInitForRomDump(sNDSHeaderExt *header, u32 headerWindow[0x1000 / sizeof(u32)]);
bool cardReadEarlyB7(u32 offset, u32 output[0x200 / sizeof(u32)]);
bool cardReadDumpSector(u32 offset, u32 output[0x200 / sizeof(u32)]);

void cardRead (u32 src, void* dest, bool nandSave);

u32 cardGetId (void);

void cardWriteNand (void* src, u32 dest, bool override);

#ifdef __cplusplus
}
#endif

#endif // READ_CARD_H

