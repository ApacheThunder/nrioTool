#pragma once
#include "ui-font.h"

namespace ui {
// BG0 is a transparent 256x192 4bpp surface. The text tiles end just
// before the map at 28 KiB. Slots 96..99 belong to the loading dots.
struct Console {
    static constexpr int first=128, tileCount=32*24, lineWords=64*lineHeight;
    static constexpr int bodyStart=64*statusHeight;
    static constexpr int bodyLines=(192-statusHeight)/lineHeight;
#ifdef XULU_BRIDGE
    static constexpr int inset=0;
#else
    static constexpr int inset=4;
#endif
    static constexpr int bodyEnd=bodyStart+bodyLines*lineWords+2*inset*64;
    static_assert(bodyEnd<=tileCount*16 && 2*inset%8==0,"Panel must fit the tile map");
    static_assert(statusHeight%8==0 && lineHeight%8==0,"Scroll whole tile rows");
    volatile uint16_t *tiles, *map;
#ifndef XULU_BRIDGE
    // BG1 shares the first two unused character tiles with BG0. Its map
    // occupies the last 2 KiB before the BG3 wallpaper at 32 KiB.
    static constexpr int panelTile=(1<<12)|1, opacity=11;
    volatile uint16_t *panel;
    int panelEnd;
    static void launchInk(volatile uint16_t *palette,uint16_t fg,uint16_t tint,uint16_t wallpaper) {
        unsigned light=3*(fg&31)+6*((fg>>5)&31)+(fg>>10&31);
        palette[17]=blend(tint,light>=160?0xA482:0xffff,9);
        uint16_t base=blend(wallpaper,palette[17],opacity);
        for (int i=1;i<=15;++i) palette[i]=blend(base,fg,i);
    }
    void coverText() {
        int bottom=y==statusInset?statusHeight:y+lineHeight+2*inset;
        int end=bottom*32/8;
        if (panelEnd>=end) return;
        // Retire both rows of dots before the report reaches them.
        if (panelEnd<=160*4 && bottom>160)
            for (int row=20;row<22;++row) for (int col=28;col<30;++col) {
                int i=row*32+col;
                map[i]=first+i;
            }
        while (panelEnd<end) panel[panelEnd++]=panelTile;
    }
#endif
    int x, y, escape;
    unsigned code, continuation, minimum;
    void clear() {
        for (int i=0;i<tileCount*16;++i) tiles[i]=0;
        for (int i=0;i<tileCount;++i) map[i]=first+i;
#ifndef XULU_BRIDGE
        while (panelEnd) panel[--panelEnd]=0;
#endif
        x=6; y=statusInset; escape=code=continuation=0;
    }
    void newline() {
        x=6;
        if (y==statusInset) { y=statusHeight; return; }
        if (y+2*lineHeight<=192) { y+=lineHeight; return; }
        // Keep the launch step pinned while scrolling the details below it.
#ifndef XULU_BRIDGE
        coverText();
#endif
        for (int i=bodyStart;i<bodyEnd-lineWords;++i) tiles[i]=tiles[i+lineWords];
        for (int i=bodyEnd-lineWords;i<bodyEnd;++i) tiles[i]=0;
        // Remove any descenders from the outgoing line in the top inset.
        for (int col=0;col<32;++col) for (int j=0;j<2*inset;++j)
            tiles[bodyStart+16*col+j]=0;
    }
    void put(unsigned c,bool verbose=false) {
        if (continuation && (c&0xc0)!=0x80) {
            continuation=0;
            put(0xfffd,verbose);
        }
        if (c==27) { escape=1; continuation=0; return; }
        if (escape) {
            if (c==unsigned("[2J"[escape-1])) {
                if (++escape==4) {
                    if (!verbose) clear();
                    else {
                        escape=0;
                        if (x!=6) newline();
                    }
                }
            } else escape=0;
            return;
        }
        if (c=='\n') { newline(); return; }
        if (c=='\r') { x=6; return; }
        if (c=='\t') { x+=16; return; }
        if (c<32) return;
        if (continuation && (c&0xc0)==0x80) {
            code=(code<<6)|(c&63);
            if (--continuation) return;
            c=scalar(code,minimum)?code:0xfffd;
        } else if (c>=194 && c<=244) {
            continuation=c<224?1:c<240?2:3;
            minimum=c<224?128:c<240?2048:65536;
            code=c&((1u<<(6-continuation))-1);
            return;
        } else continuation=0;
        const uint8_t *g=glyph(c);
        if (x+g[0]>250) newline();
#ifndef XULU_BRIDGE
        coverText();
#endif
        drawGlyph(g,x,y+(y>=statusHeight?inset:0),[this](int px,int py,unsigned alpha) {
            unsigned at=(py/8*32+px/8)*16+py%8*2+(px%8)/4;
            unsigned shift=4*(px%4);
            tiles[at]=(tiles[at]&~(15u<<shift))|(alpha<<shift);
        });
        x+=g[0];
    }
};
}
