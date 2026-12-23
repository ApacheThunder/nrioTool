#include <nds.h>
#include <sys/iosupport.h>
#include <stdio.h>
#include "ui-console.h"
#include "browser-state.h"
#include "native/launch-spinner.h"

namespace ui {
static Console console;
static ssize_t writeConsole(struct _reent *,void *,const char *data,size_t len) {
#ifndef XULU_BRIDGE
    browser::traceText(data,len);
    const bool verbose=browser::verboseLaunch;
#else
    const bool verbose=false;
#endif
    for (size_t i=0;i<len;++i) console.put(uint8_t(data[i]),verbose);
    return len;
}
void clearConsole() { console.clear(); }

void consoleInk(uint16_t fg,uint16_t bg,uint16_t wallpaper) {
#ifdef XULU_BRIDGE
    (void)wallpaper;
    for (int i=1;i<=15;++i) BG_PALETTE_SUB[i]=blend(bg,fg,i);
#else
    Console::launchInk(BG_PALETTE_SUB,fg,bg,wallpaper);
#endif
}
// A quiet recovery boot needs the save log without initializing video.
void connectConsole() {
    static devoptab_t device={};
    if (devoptab_list[STD_OUT]==&device && devoptab_list[STD_ERR]==&device) return;
    device.name="ui";
    device.write_r=writeConsole;
    devoptab_list[STD_OUT]=devoptab_list[STD_ERR]=&device;
    setvbuf(stdout,nullptr,_IONBF,0);
    setvbuf(stderr,nullptr,_IONBF,0);
}
void initConsole() {
    int layer=bgInitSub(0,BgType_Text4bpp,BgSize_T_256x256,14,0);
    uint16_t *gfx=bgGetGfxPtr(layer), *map=bgGetMapPtr(layer);
    console.tiles=gfx+Console::first*16;
    console.map=map;
#ifndef XULU_BRIDGE
    int overlay=bgInitSub(1,BgType_Text4bpp,BgSize_T_256x256,15,0);
    console.panel=bgGetMapPtr(overlay);
    console.panelEnd=Console::tileCount;
    for (int i=0;i<16;++i) { gfx[i]=0; gfx[16+i]=0x1111; }
    bgSetPriority(layer,0);
    bgSetPriority(overlay,1);
    REG_BLDCNT_SUB=BLEND_ALPHA|BLEND_SRC_BG1|BLEND_DST_BG3;
    REG_BLDALPHA_SUB=Console::opacity|((16-Console::opacity)<<8);
#endif
    consoleInk(0xffff,statusBackground,statusBackground);
    console.clear();
#ifndef XULU_BRIDGE
    xulu_spinner_init(map,gfx,BG_PALETTE_SUB);
    irqSet(IRQ_VBLANK,xulu_spinner_vblank);
#endif
    connectConsole();
}
}
