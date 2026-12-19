#pragma once
#include "ui-atlas.h"

namespace ui {
constexpr int lineHeight=16;
constexpr int statusInset=4, statusHeight=lineHeight+2*statusInset;
constexpr uint16_t statusBackground=0x8000 | 2 | (7<<5) | (14<<10);
enum Align { Left, Center, Right };

inline const uint8_t *glyph(unsigned c) {
    unsigned i='?'-32;
    if (c>=32 && c<=126) i=c-32;
    else if (c>=160 && c<=255) i=c-160+95;
    else if (c==0x2026) i=191;
    else if (c==0x2122) i=192;
    else if (c==0x2019) i=193;
    else if (c==0x2013) i=194;
    else if (c==0x2014) i=195;
    return atlas+offsets[i];
}

// Keep filename clipping and rendering on the same UTF-8 boundaries.
inline unsigned next(const char *&s) {
    unsigned c=uint8_t(*s++);
    if (c<128) return c;
    if (c<194 || c>244) return '?';
    int n=c<224?1:c<240?2:3;
    c&=(1u<<(6-n))-1;
    while (n--) {
        if ((*s&0xc0)!=0x80) return '?';
        c=(c<<6)|(*s++&63);
    }
    return c;
}
inline int measure(const char *s) {
    int w=0;
    while (*s) w+=glyph(next(s))[0];
    return w;
}

template<class Plot>
inline void drawGlyph(const uint8_t *g, int x,int y, Plot plot) {
    int n=0;
    for (int j=g[1];j<g[2];++j) for (int i=0;i<g[0];++i,++n) {
        unsigned alpha=(g[3+n/2]>>((n&1)*4))&15;
        if (alpha) plot(x+i,y+j,alpha);
    }
}

inline uint16_t blend(uint16_t bg,uint16_t fg,unsigned a) {
    if (a==15) return fg;
    unsigned inv=16-a;
    unsigned rb=(((bg&0x7c1f)*inv+(fg&0x7c1f)*a)>>4)&0x7c1f;
    unsigned g=(((bg&0x03e0)*inv+(fg&0x03e0)*a)>>4)&0x03e0;
    return 0x8000|rb|g;
}

inline void label(uint16_t *screen,int x,int y,int available,const char *s,
                  uint16_t ink,Align align=Left) {
    const uint8_t *ellipsis=glyph(0x2026);
    int length=measure(s);
    bool trim=length>available;
    if (trim && available<ellipsis[0]) return;
    int budget=trim?available-ellipsis[0]:available;
    if (align==Center && !trim) x+=(available-length)/2;
    if (align==Right && !trim) x+=available-length;
    auto plot=[&](int px,int py,unsigned a) {
        uint16_t &dst=screen[py*256+px];
        dst=blend(dst,ink,a);
    };
    while (*s) {
        const uint8_t *g=glyph(next(s));
        if (g[0]>budget) break;
        drawGlyph(g,x,y,plot);
        x+=g[0]; budget-=g[0];
    }
    if (trim) drawGlyph(ellipsis,x,y,plot);
}
// Slide a UTF-8 label without drawing past either edge of its viewport.
inline void marquee(uint16_t *screen,int x,int y,int width,const char *s,int offset,uint16_t ink) {
    int pen=x-offset;
    while (*s && pen<x+width) {
        const uint8_t *g=glyph(next(s));
        if (pen+g[0]>x) drawGlyph(g,pen,y,[&](int px,int py,unsigned alpha){
            if (px<x || px>=x+width) return;
            auto &dst=screen[py*256+px];
            dst=blend(dst,ink,alpha);
        });
        pen+=g[0];
    }
}

void consoleInk(uint16_t fg,uint16_t bg,uint16_t wallpaper);
void initConsole();
void clearConsole();
}
