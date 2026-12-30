/*---------------------------------------------------------------------------------

initSystem.c -- Code for initialising the DS

Copyright (C) 2007 - 2021
	Dave Murphy (WinterMute)

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any
damages arising from the use of this software.

Permission is granted to anyone to use this software for any
purpose, including commercial applications, and to alter it and
redistribute it freely, subject to the following restrictions:

1.	The origin of this software must not be misrepresented; you
must not claim that you wrote the original software. If you use
this software in a product, an acknowledgment in the product
documentation would be appreciated but is not required.

2.	Altered source versions must be plainly marked as such, and
must not be misrepresented as being the original software.

3.	This notice may not be removed or altered from any source
distribution.

---------------------------------------------------------------------------------*/
// Modified for XuluMenu, XuluDisk and nrioTool. Keep the legacy libnds
// startup sequence but never include VCOUNT in a register clear.
#include <nds.h>
#include <time.h>

// libnds 1.x keeps this layout in its private libnds_internal.h.
// Use the SDK's own time_t size and alignment for the shared clock.
struct StartupIPC {
    s16 touch[6];
    u16 buttons;
    time_t unixTime;
    struct __bootstub *bootcode;
};
extern time_t *punixTime;
extern char *fake_heap_end;

void initSystem(void)
{
    for (int i=0; i<4; ++i) {
        DMA_CR(i)=0;
        DMA_SRC(i)=0;
        DMA_DEST(i)=0;
        TIMER_CR(i)=0;
        TIMER_DATA(i)=0;
    }

    // A word write at 0x04000004 also hits the scanline counter at +6.
    // Reset the two display engines separately, leaving LCD timing alone.
    REG_DISPCNT=0;
    REG_DISPCNT_SUB=0;
    REG_DISPSTAT=0; // 16-bit store only
    dmaFillWords(0,(void *)0x04000008,0x4c);
    dmaFillWords(0,(void *)0x04001008,0x4c);

    vramDefault();
    VRAM_E_CR=0;
    VRAM_F_CR=0;
    VRAM_G_CR=0;
    VRAM_H_CR=0;
    VRAM_I_CR=0;

    if (isDSiMode()) setCpuClock(true);
    irqInit();
    fifoInit();
    fifoSetValue32Handler(FIFO_SYSTEM,systemValueHandler,0);
    fifoSetDatamsgHandler(FIFO_SYSTEM,systemMsgHandler,0);

    volatile struct StartupIPC *ipc=(volatile struct StartupIPC *)0x02fff000;
    ipc->buttons=0xffff;
    punixTime=(time_t *)memUncached((void *)&ipc->unixTime);
    ipc->bootcode=(struct __bootstub *)fake_heap_end;
    irqEnable(IRQ_VBLANK);
}
