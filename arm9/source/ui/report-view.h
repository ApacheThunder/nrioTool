#pragma once
#include "browser-art.h"

// The existing tools position individual fields with ANSI cursor commands.
// Keep those semantics, but lay out their completed lines with the same
// bitmap, typeface, selection and button colors as the file browser.
namespace reportView {
struct Line {
    char text[33];
    bool selected, key, marked;
};

inline void fit(uint8_t *dst, int x, int y, int w, int h, const char *s, picker::Ink ink) {
    const int length=ui::measure(s);
    if (!length) return;
    if (length<=w && h>=16) {
        picker::text(dst,x,y+(h-16)/2,w,s,ink);
        return;
    }
    // Dense diagnostic pages must retain every row and every hex digit.
    const int width=length<w?length:w;
    const int height=h<16?h:16;
    // Avoid a software divide per pixel on the ARM9.
    const unsigned scale=(width<<16)/length;
    unsigned pen=0;
    while (*s) {
        const auto glyph=ui::glyph(ui::next(s));
        ui::drawGlyph(glyph,pen,0,[&](int gx,int gy,unsigned alpha) {
            if (!alpha || gx<0 || gx>=length || gy<0 || gy>=16) return;
            auto &p=dst[(y+gy*height/16)*256+x+((gx*scale)>>16)];
            const unsigned value=ink+alpha-1;
            if (p<ink || p>=ink+15 || p<value) p=value;
        });
        pen+=glyph[0];
    }
}

inline unsigned collect(const uint16_t *map,unsigned cols,unsigned rows,unsigned offset,
                        unsigned queued,Line *lines) {
    bool keys=false;
    unsigned count=0;
    for (unsigned i=0;i<rows;++i,map+=32) {
        Line &r=lines[count];
        r={};
        unsigned n=0;
        for (unsigned j=0;j<cols;j++) {
            unsigned c=((map[j]&1023)-offset)&1023;
            char ch=c<95?char(c+32):'?';
            if (!n && ch==' ') continue;
            if (ch!=' ' && (map[j]>>12)==queued && queued!=15) r.marked=true;
            r.text[n++]=ch;
        }
        while (n && r.text[n-1]==' ') --n;
        r.text[n]=0;
        if (!n) continue;
        if (!strcmp(r.text,"+--------- BUTTONS ----------+")) { keys=true; continue; }
        if (keys && !strcmp(r.text,"+----------------------------+")) { keys=false; continue; }
        r.key=keys;
        if (keys && n>2 && r.text[0]=='|' && r.text[n-1]=='|') {
            r.text[--n]=0;
            memmove(r.text,r.text+1,n);
        }
        r.selected=r.text[0]=='>';
        ++count;
    }
    return count;
}

inline void render(browserArt::Canvas &canvas,const Line *lines,unsigned count) {
    using namespace picker;
    canvas.heading("");
    if (!count) return;
    const bool title=!lines[0].selected && !lines[0].key && !lines[0].marked;
    const int body=count-int(title);
    const int pitch=body>0 && 164/body<18 ? 164/body : 18;
    const int top=title ? 27 : 3;
    const int step=title ? pitch : (188/int(count)<18?188/int(count):18);
    if (title) fit(canvas.p,10,6,236,16,lines[0].text,Title);
    if (body) canvas.shade(6,top,244,body*step+1);
    for (unsigned i=title;i<count;++i) {
        const Line &row=lines[i];
        const int y=top+(int(i)-int(title))*step;
        const bool control=row.key || (i+1==count && (strstr(row.text,"Back") ||
                           strstr(row.text,"Cancel") || strstr(row.text,"Continue")));
        if (row.selected || control) {
            canvas.panel(8,y,240,step,row.selected?WORK_ACCENT:WORK_EDGE);
            canvas.panel(9,y+1,238,step-2,row.selected?WORK_FOCUS:WORK_PANEL);
        }
        const int inset=step>=12?1:0;
        fit(canvas.p,13,y+inset,230,step-2*inset,row.text,
            row.selected ? Selected : row.marked ? Mark : control ? Title : Normal);
    }
}
}
