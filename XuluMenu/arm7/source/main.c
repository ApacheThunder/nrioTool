/*
	DSXulu
	DS-Xtreme Universal Loader
	By lifehackerhansol

	SPDX-License-Identifier: 0BSD
*/

#include <nds.h>
#ifdef XULU_STANDALONE_TWL
#include "../../arm9/source/slot1/read_card.h"
#endif

#include "../../common/twl-launch-ipc.h"

static void VblankHandler(void) {}

static void report_twl_layout(void)
{
    if (XULU_TWL_LAYOUT->request != XULU_TWL_LAYOUT_REQUEST ||
        XULU_TWL_LAYOUT->ready == XULU_TWL_LAYOUT_READY) return;
    XULU_TWL_LAYOUT->mbk[0] = REG_MBK6;
    XULU_TWL_LAYOUT->mbk[1] = REG_MBK7;
    XULU_TWL_LAYOUT->mbk[2] = REG_MBK8;
    XULU_TWL_LAYOUT->scfg_ext = REG_SCFG_EXT;
    XULU_TWL_LAYOUT->dsi_mode = isDSiMode();
    XULU_TWL_LAYOUT->ready = XULU_TWL_LAYOUT_READY;
}

static void service_twl_handoff(void)
{
    const u32 request = XULU_TWL_LAYOUT->request;
#ifdef XULU_STANDALONE_TWL
    if (request == XULU_TWL_CARD_INIT_REQUEST && !XULU_TWL_LAYOUT->ready) {
        u32 board = 0;
        const u32 status = xulu_slot1_enter_data_mode(&board);
        XULU_TWL_LAYOUT->mbk[0] = status;
        XULU_TWL_LAYOUT->mbk[1] = board;
        XULU_TWL_LAYOUT->ready = XULU_TWL_CARD_INIT_DONE;
        return;
    }
#endif
    if (request == XULU_TWL_HANDOFF_PREPARE) {
        if (!XULU_TWL_LAYOUT->ready) {
            const u32 entry = *(const vu32 *)XULU_TWL_LOADER_ENTRY;
            XULU_TWL_LAYOUT->mbk[1] = entry;
            XULU_TWL_LAYOUT->ready = entry == XULU_TWL_LAYOUT->mbk[0]
                ? XULU_TWL_HANDOFF_READY : XULU_TWL_HANDOFF_BAD_VRAM;
        }
    } else if (request == XULU_TWL_HANDOFF_RELEASE &&
               XULU_TWL_LAYOUT->ready == XULU_TWL_HANDOFF_READY) {
        REG_IME = 0;
        ((void (*)(void))XULU_TWL_LOADER_ENTRY)();
    }
}

int main(void) {
	ledBlink(0);

	irqInit();
	fifoInit();
	installSystemFIFO();
	installSoundFIFO();
	irqSet(IRQ_VBLANK, VblankHandler);
	irqEnable(IRQ_VBLANK);

	// Keep the shared wall clock live without changing the RTC interrupt setup.
	resyncClock();
	unsigned clockFrames = 0;
    bool inputEnabled=false, calibrated=false;
	while(1) {
		swiWaitForVBlank();
		report_twl_layout();
		service_twl_handoff();
        // Only the interactive browser owns touch sampling. Never poll
        // the digitizer during save transfers or the loader handoff.
        if (fifoCheckValue32(FIFO_USER_02)) {
            inputEnabled=fifoGetValue32(FIFO_USER_02)!=0;
            if (inputEnabled && !calibrated) {
                readUserSettings();
                if (PersonalData->calX1!=PersonalData->calX2 &&
                    PersonalData->calY1!=PersonalData->calY2) {
                    touchInit();
                    calibrated=true;
                }
            }
        }
        if (inputEnabled && calibrated) inputGetAndSend();
		if (++clockFrames == 30) {
			resyncClock();
			clockFrames = 0;
		}

		if(fifoCheckValue32(FIFO_USER_01)) {
			fifoGetValue32(FIFO_USER_01);
			break;
		}
	}
	return 0;
}
