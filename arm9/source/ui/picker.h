#pragma once

#include <stdio.h>
#include <string.h>
#include "ui.h"
// Use the same compact M PLUS Rounded 1c Medium atlas as XuluDisk.
// The full international atlas belongs to the file-based XuluMenu build.
#define XULU_BRIDGE
#include "../../../XuluMenu/arm9/source/ui-font.h"
#undef XULU_BRIDGE

namespace picker {
constexpr unsigned rows=7, top=28, step=20, height=19;
constexpr unsigned none=~0u;
constexpr uint16_t rgb(unsigned r,unsigned g,unsigned b) { return r | g<<5 | b<<10; }
enum Ink { Normal=16, Selected=32, Caption=48, Title=64, Key=80, Field=96, Mark=112, ActiveMark=128 };

// The original bitmap uses indices 0-77. Keep its colors at the high
// end of the palette, skipping every console ink slot (including 255).
// Pickers reuse the workspace-only text ramps for a shaded copy.
constexpr unsigned artColors=82;
constexpr unsigned artIndex(unsigned i) { return 254-i-i/15; }
constexpr unsigned shadeIndex(unsigned i) { return Key+i+i/15; }
static_assert(shadeIndex(artColors-1)<artIndex(artColors-1));

inline void palette(volatile uint16_t *pal,const uint16_t *art,bool menu) {
    pal[WORK_BG]=rgb(1,3,7);
    pal[WORK_PANEL]=rgb(2,5,10);
    pal[WORK_KEY]=rgb(4,8,14);
    pal[WORK_EDGE]=rgb(6,12,18);
    pal[WORK_FOCUS]=rgb(3,11,18);
    pal[WORK_ACCENT]=rgb(7,26,31);
    pal[WORK_INPUT]=rgb(2,4,8);
    // Reserve index 15 of each palette bank for the tile console.
    auto ramp=[&](Ink base,int bg,uint16_t color) {
        for(unsigned a=1;a<=15;++a) pal[base+a-1]=ui::blend(pal[bg],color,a);
    };
    ramp(Normal,WORK_PANEL,rgb(27,30,31));
    ramp(Selected,WORK_FOCUS,rgb(31,31,31));
    ramp(Caption,WORK_BG,rgb(19,24,29));
    ramp(Title,WORK_BG,rgb(28,31,31));
    ramp(Key,WORK_KEY,rgb(27,30,31));
    ramp(Field,WORK_INPUT,rgb(21,26,30));
    ramp(Mark,WORK_PANEL,rgb(31,20,9));
    ramp(ActiveMark,WORK_FOCUS,rgb(31,22,10));
    for (unsigned i=0;i<artColors;++i) {
        pal[artIndex(i)]=art[i];
        if (menu) pal[shadeIndex(i)]=ui::blend(art[i],rgb(0,2,8),8);
    }
}

// The bitmap is 8 bpp. Render to RAM before copying to halfword-only VRAM.
inline void text(uint8_t *dst,int x,int y,int width,const char *s,Ink ink,
                 ui::Align align=ui::Left,int scroll=-1) {
    int pen=x;
    int end=x+width;
    const int length=ui::measure(s);
    const auto dots=ui::glyph(0x2026);
    bool trim=scroll<0 && length>width;
    if (scroll>=0) pen-=scroll;
    else if (trim) end-=dots[0];
    else if (align==ui::Center) pen+=(width-length)/2;
    else if (align==ui::Right) pen+=width-length;
    auto plot=[&](int px,int py,unsigned a) {
        if (px>=x && px<x+width && a) dst[py*256+px]=ink+a-1;
    };
    while (*s && pen<end) {
        auto glyph=ui::glyph(ui::next(s));
        if (scroll<0 && pen+glyph[0]>end) break;
        if (pen+glyph[0]>x) ui::drawGlyph(glyph,pen,y,plot);
        pen+=glyph[0];
    }
    if (trim) ui::drawGlyph(dots,pen,y,plot);
}

struct Layout {
    unsigned count,first,selected;
    unsigned start() const { return top+(rows-(count<rows?count:rows))*step/2; }
    unsigned hit(unsigned x,unsigned y) const {
        if (x<8 || x>=248 || y<start()) return none;
        unsigned offset=y-start(), row=offset/step;
        if (row>=rows || first+row>=count || offset%step>=height) return none;
        return first+row;
    }
    void reveal() {
        if (selected<first) first=selected;
        if (selected>=first+rows) first=selected-rows+1;
    }
    void page(bool forward) {
        if (count<=rows) return;
        if (forward) selected=selected+rows<count?selected+rows:count-1;
        else selected=selected>=rows?selected-rows:0;
        first=selected/rows*rows;
        if (first+rows>count) first=count-rows;
    }
};

inline void backdrop(uint8_t *dst,const uint8_t *art) {
    for (unsigned i=0;i<256*192;++i)
        dst[i]=art[i]<artColors?artIndex(art[i]):unsigned(WORK_BG);
}

inline void render(uint8_t *dst,const uint8_t *art,const char *title,
                   const char *const *names,Layout menu,bool exit) {
    backdrop(dst,art);
    auto shade=[&](int x,int y,int w,int h) {
        for (int row=y;row<y+h;++row) {
            for (int i=row*256+x;i<row*256+x+w;++i)
                dst[i]=art[i]<artColors?shadeIndex(art[i]):unsigned(WORK_PANEL);
        }
    };
    auto box=[&](int x,int y,int w,int h,int ink) {
        for(int i=0;i<h;++i) memset(dst+(y+i)*256+x,ink,w);
    };
    auto panel=[&](int x,int y,int w,int h,int ink) {
        box(x+3,y,w-6,h,ink);
        box(x+1,y+1,w-2,h-2,ink);
        box(x,y+3,w,h-6,ink);
    };
    shade(0,0,256,25);
    shade(0,170,256,22);
    box(0,0,256,2,WORK_ACCENT);
    for(int i=0;i<3;i++) box(11,7+5*i,12,3,i?WORK_ACCENT:Title+14);
    text(dst,30,6,165,title,Title);
    char pos[20];
    snprintf(pos,sizeof pos,"%u / %u",menu.count?menu.selected+1:0,menu.count);
    text(dst,196,6,50,pos,Caption,ui::Right);
    if (!menu.count) text(dst,8,86,240,"No tools available",Caption,ui::Center);
    for (unsigned i=0;i<rows && menu.first+i<menu.count;i++) {
        int y=menu.start()+i*step;
        bool active=menu.first+i==menu.selected;
        if (active) {
            panel(8,y,240,height,WORK_ACCENT);
            panel(9,y+1,238,height-2,WORK_FOCUS);
            for(int n=0;n<=4;n++) {
                box(231+n,y+5+n,2,1,WORK_ACCENT);
                box(231+n,y+13-n,2,1,WORK_ACCENT);
            }
        } else shade(8,y,240,height);
        text(dst,18,y+2,209,names[i],active?Selected:Normal);
    }
    if (menu.count>rows) {
        box(251,top,3,rows*step-1,WORK_EDGE);
        unsigned h=rows*step*rows/menu.count;
        box(251,top+(rows*step-1-h)*menu.selected/(menu.count-1),3,h,WORK_ACCENT);
    }
    const char *keys=menu.count>rows?"<    Page    >":"D-pad  Move";
    text(dst,10,172,106,keys,Caption);
    text(dst,129,172,117,exit?"A  Select    B  Exit":"A  Select    B  Back",Title,ui::Right);
}
}
