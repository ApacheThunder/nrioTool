#include <nds.h>
#include <sys/iosupport.h>
#include <stdio.h>
#include "ui-console.h"
#include "browser-state.h"
#include "native/launch-spinner.h"

namespace ui {
static Console console;
static ssize_t writeConsole(struct _reent *,void *,const char *data,size_t len) {
    browser::traceText(data,len);
    for (size_t i=0;i<len;++i) console.put(uint8_t(data[i]));
    return len;
}
void clearConsole() { console.clear(); }

void consoleInk(uint16_t fg,uint16_t bg) {
    for (int i=1;i<=15;++i) BG_PALETTE_SUB[i]=blend(bg,fg,i);
}
void initConsole() {
    int layer=bgInitSub(0,BgType_Text4bpp,BgSize_T_256x256,14,0);
    uint16_t *gfx=bgGetGfxPtr(layer), *map=bgGetMapPtr(layer);
    console.tiles=gfx+Console::first*16;
    console.map=map;
    consoleInk(0xffff,statusBackground);
    console.clear();
    xulu_spinner_init(map,gfx,BG_PALETTE_SUB);
    irqSet(IRQ_VBLANK,xulu_spinner_vblank);
    static devoptab_t device={};
    device.name="ui";
    device.write_r=writeConsole;
    devoptab_list[STD_OUT]=devoptab_list[STD_ERR]=&device;
    setvbuf(stdout,nullptr,_IONBF,0);
    setvbuf(stderr,nullptr,_IONBF,0);
}
}
