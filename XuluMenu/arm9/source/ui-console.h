#pragma once
#include "ui-font.h"

namespace ui {
// BG0 is a transparent 256x192 4bpp surface. The text tiles end just
// before the map at 28 KiB. Slots 96..99 belong to the loading dots.
struct Console {
    static constexpr int first=128, tileCount=32*24, lineWords=64*lineHeight;
    static constexpr int bodyStart=64*statusHeight;
    static constexpr int bodyLines=(192-statusHeight)/lineHeight;
    static constexpr int bodyEnd=bodyStart+bodyLines*lineWords;
    static_assert(statusHeight%8==0 && lineHeight%8==0,"Scroll whole tile rows");
    volatile uint16_t *tiles, *map;
    int x, y, escape;
    unsigned code, continuation;
    void clear() {
        for (int i=0;i<tileCount*16;++i) tiles[i]=0;
        for (int i=0;i<tileCount;++i) map[i]=first+i;
        x=6; y=statusInset; escape=code=continuation=0;
    }
    void newline() {
        x=6;
        if (y==statusInset) { y=statusHeight; return; }
        if (y+2*lineHeight<=192) { y+=lineHeight; return; }
        // Keep the launch step pinned while scrolling the details below it.
        for (int i=bodyStart;i<bodyEnd-lineWords;++i) tiles[i]=tiles[i+lineWords];
        for (int i=bodyEnd-lineWords;i<bodyEnd;++i) tiles[i]=0;
    }
    void put(unsigned c) {
        if (c==27) { escape=1; continuation=0; return; }
        if (escape) {
            if (c==unsigned("[2J"[escape-1])) {
                if (++escape==4) clear();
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
            c=code;
        } else if (c>=194 && c<=244) {
            continuation=c<224?1:c<240?2:3;
            code=c&((1u<<(6-continuation))-1);
            return;
        } else continuation=0;
        const uint8_t *g=glyph(c);
        if (x+g[0]>250) newline();
        // A long error report can occupy the two tiles used by the dots.
        if (y<176 && y+lineHeight>160 && x+g[0]>224) {
            for (int row=20;row<22;++row) for (int col=28;col<30;++col) {
                int i=row*32+col;
                map[i]=first+i;
            }
        }
        drawGlyph(g,x,y,[this](int px,int py,unsigned alpha) {
            unsigned at=(py/8*32+px/8)*16+py%8*2+(px%8)/4;
            unsigned shift=4*(px%4);
            tiles[at]=(tiles[at]&~(15u<<shift))|(alpha<<shift);
        });
        x+=g[0];
    }
};
}
