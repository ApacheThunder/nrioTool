#pragma once
#include "browser-art.h"

namespace operation {
inline void startup(browserArt::Canvas canvas, bool autoBoot) {
    using namespace picker;
    backdrop(canvas.p,canvas.art);
    canvas.panel(36,68,184,56,WORK_EDGE);
    canvas.panel(37,69,182,54,WORK_PANEL);
    canvas.panel(37,69,182,27,WORK_FOCUS);
    canvas.box(37,92,182,4,WORK_FOCUS);
    text(canvas.p,40,76,176,autoBoot?"Launching XuluMenu":"Checking Cart",Selected,ui::Center);
    text(canvas.p,40,100,176,"Please wait...",Normal,ui::Center);
}

// One tab separates a label from a value. Paths use their own full row.
// Keep the same seven-row budget for confirmations and progress messages.
inline void render(browserArt::Canvas &canvas,const char *title,const char *body,
                   const char *accept,const char *cancel) {
    using namespace picker;
    canvas.heading(title);
    canvas.shade(6,32,244,130);
    unsigned row=0;
    while (body && *body && row<7) {
        const char *end=strchr(body,'\n');
        size_t n=end?size_t(end-body):strlen(body);
        if (n) {
            char line[96];
            n=n<sizeof line?n:sizeof line-1;
            memcpy(line,body,n);
            line[n]=0;
            int y=35+18*row;
            char *value=strchr(line,'\t');
            if (value) {
                *value++=0;
                int width=ui::measure(line)+6;
                if (width>116) width=116;
                text(canvas.p,14,y,width,line,Caption);
                text(canvas.p,14+width,y,228-width,value,Normal,ui::Right);
            } else if (line[0]=='!') {
                canvas.panel(9,y-1,238,18,WORK_FOCUS);
                canvas.box(10,y+1,2,14,browserArt::Gold);
                text(canvas.p,16,y,224,line+1,Selected);
            } else if (line[0]=='#') {
                text(canvas.p,14,y,228,line+1,Caption);
            } else {
                text(canvas.p,14,y,228,line,Normal);
            }
            ++row;
        }
        body=end?end+1:nullptr;
    }
    if (cancel) {
        canvas.button(6,166,151,23,accept,true);
        canvas.button(162,166,88,23,cancel,false);
    } else if (accept) {
        canvas.shade(0,168,256,24);
        text(canvas.p,6,172,244,accept,Title,ui::Center);
    }
}
}
