#pragma once
#include "ui-atlas.h"
#ifndef XULU_BRIDGE
#include "ui-extra.h"
#endif

namespace ui {
constexpr int lineHeight=16;
constexpr int statusInset=4, statusHeight=lineHeight+2*statusInset;
constexpr uint16_t statusBackground=0x8000 | 2 | (7<<5) | (14<<10);
enum Align { Left, Center, Right };

#ifndef XULU_BRIDGE
template<unsigned N>
inline unsigned lookup(const uint32_t (&values)[N],unsigned c) {
    unsigned lo=0,hi=N;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (values[mid]<c) lo=mid+1;
        else hi=mid;
    }
    return lo<N && values[lo]==c ? lo : N;
}
#endif

#ifdef XULU_APFIX
#include "ui-compact.h"
#endif
inline const uint8_t *glyph(unsigned c) {
    unsigned i='?'-32;
    if (c>=32 && c<=126) i=c-32;
    else if (c>=160 && c<=255) i=c-160+95;
    else if (c==0x2026) i=191;
    else if (c==0x2122) i=192;
    else if (c==0x2019) i=193;
    else if (c==0x2013) i=194;
    else if (c==0x2014) i=195;
#ifndef XULU_BRIDGE
    else {
#ifdef XULU_APFIX
        unsigned offset=compact.find(c);
        return extraAtlas+(offset==~0u?compact.find(0x25a1):offset);
#else
        unsigned at=lookup(extraPoints,c);
        if (at==sizeof(extraPoints)/sizeof(*extraPoints)) at=lookup(extraPoints,0x25a1);
        return extraAtlas+extraOffsets[at];
#endif
    }
#endif
    return atlas+offsets[i];
}

inline bool scalar(unsigned c,unsigned minimum) {
    return c>=minimum && c<=0x10ffff && (c<0xd800 || c>0xdfff);
}
inline unsigned decode(const char *&s) {
    unsigned c=uint8_t(*s);
    if (!c) return 0;
    ++s;
    if (c<128) return c;
    if (c<194 || c>244) return 0xfffd;
    int n=c<224?1:c<240?2:3;
    const unsigned minimum=n==1?128:n==2?2048:65536;
    c&=(1u<<(6-n))-1;
    while (n--) {
        if ((*s&0xc0)!=0x80) return 0xfffd;
        c=(c<<6)|(*s++&63);
    }
    return scalar(c,minimum)?c:0xfffd;
}

// Use the same boundaries for measurement, clipping and marquee drawing.
inline unsigned next(const char *&s) {
    unsigned c=decode(s);
#ifndef XULU_BRIDGE
    while (c<=0xffff && uint8_t(*s)>=0xc0) {
        const char *after=s;
        unsigned mark=decode(after);
        if (!(mark>=0x300 && mark<=0x36f) && mark!=0x3099 && mark!=0x309a) break;
        unsigned at=lookup(pairKeys,(c<<16)|mark);
        if (at==sizeof(pairKeys)/sizeof(*pairKeys)) break;
        c=pairValues[at];
        s=after;
    }
#endif
    return c;
}
inline int measure(const char *s) {
    int w=0;
    while (*s) w+=glyph(next(s))[0];
    return w;
}

template<class Plot>
inline void drawGlyph(const uint8_t *g, int x,int y, Plot plot) {
#ifndef XULU_BRIDGE
    if (g[1]&128) {
        static constexpr uint8_t coverage[]={0,2,4,6,9,11,13,15};
        const uint8_t *src=g+3;
        unsigned bits=0,held=0;
        for (int j=g[1]&127;j<g[2];++j) for (int i=0;i<g[0];++i) {
            if (held<3) { bits|=unsigned(*src++)<<held; held+=8; }
            unsigned alpha=coverage[bits&7];
            if (alpha) plot(x+i,y+j,alpha);
            bits>>=3;
            held-=3;
        }
        return;
    }
#endif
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
