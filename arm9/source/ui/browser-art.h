#pragma once
#include "browser-view.h"
#include "picker.h"

namespace browserArt {
using namespace picker;
enum { Gold=8, LightGold, DarkGold, Paper, Fold, Shadow, Tick };
inline void colors(volatile uint16_t *pal,const uint16_t *art) {
    palette(pal,art,true);
    pal[Gold]=picker::rgb(31,23,6);
    pal[LightGold]=picker::rgb(31,29,15);
    pal[DarkGold]=picker::rgb(23,13,3);
    pal[Paper]=picker::rgb(24,28,31);
    pal[Fold]=picker::rgb(10,19,27);
    pal[Shadow]=picker::rgb(1,3,6);
    pal[Tick]=picker::rgb(12,30,20);
}

struct Canvas {
    uint8_t *p;
    const uint8_t *art;
    void box(int x,int y,int w,int h,int color) {
        for(int j=0;j<h;++j) memset(p+256*(y+j)+x,color,w);
    }
    void panel(int x,int y,int w,int h,int color) {
        box(x+3,y,w-6,h,color);
        box(x+1,y+1,w-2,h-2,color);
        box(x,y+3,w,h-6,color);
    }
    void shade(int x,int y,int w,int h) {
        for(int j=y;j<y+h;++j)
            for(int i=j*256+x;i<j*256+x+w;++i)
                p[i]=art[i]<artColors?shadeIndex(art[i]):unsigned(WORK_PANEL);
    }
    void button(int x,int y,int w,int h,const char *label,bool active) {
        panel(x,y,w,h,active?WORK_ACCENT:WORK_EDGE);
        panel(x+1,y+1,w-2,h-2,active?WORK_FOCUS:WORK_PANEL);
        text(p,x+2,y+(h-16)/2,w-4,label,active?Selected:Normal,ui::Center);
    }
    void icon(int x,int y,bool folder,bool marked) {
        if (folder) {
            box(x,y+2,14,10,Shadow);
            box(x,y,6,3,Gold);
            box(x,y+2,14,9,DarkGold);
            box(x,y+4,14,7,Gold);
            box(x,y+4,14,1,LightGold);
        } else {
            box(x+2,y,10,13,Shadow);
            box(x+2,y,7,12,Paper);
            box(x+9,y+3,3,9,Paper);
            box(x+9,y+1,1,3,Fold);
            box(x+10,y+2,1,2,Fold);
            box(x+4,y+5,6,1,Fold);
            box(x+4,y+8,5,1,Fold);
        }
        if (marked) {
            panel(x+5,y+4,11,10,Shadow);
            for(int i=0;i<3;++i) box(x+7+i,y+8+i,2,2,Tick);
            for(int i=0;i<5;++i) box(x+9+i,y+10-i,2,2,Tick);
        }
    }
    void heading(const char *title) {
        backdrop(p,art);
        shade(0,0,256,26);
        box(0,0,256,2,WORK_ACCENT);
        text(p,10,6,236,title,Title);
    }

    void help(const char *title,const char *first,const char *second,const char *third,
              const char *detail,const char *name) {
        heading(title);
        shade(6,34,244,74);
        if (name) {
            text(p,16,42,224,detail?detail:"Selected item",Caption);
            nameLines(name,64);
        } else {
            text(p,16,45,224,"File Browser",Caption);
            text(p,16,72,224,detail?detail:"Button guide",Title);
        }
        shade(6,117,244,69);
        const char *hints[]={first,second,third};
        for (int i=0;i<3;i++) {
            if (!hints[i]) continue;
            int y=122+21*i;
            const char *label=strstr(hints[i],"  ");
            if (label && label-hints[i]<=8) {
                char key[9]={};
                memcpy(key,hints[i],label-hints[i]);
                while (*label==' ') ++label;
                panel(14,y,62,17,WORK_FOCUS);
                text(p,15,y+1,60,key,Selected,ui::Center);
                text(p,84,y+1,157,label,Normal);
            } else text(p,15,y,226,hints[i],Normal);
        }
    }

    void dialog(const char *title,const char *body,const char *controls,int percent,int focus) {
        heading(title);
        shade(6,32,244,131);
        int y=38;
        if (percent>=0) {
            char value[12];
            snprintf(value,sizeof value,"%d%%",percent);
            panel(188,5,60,18,WORK_FOCUS);
            text(p,188,6,60,value,Selected,ui::Center);
            panel(15,45,226,12,WORK_BG);
            int fill=222*(percent>100?100:percent)/100;
            if (fill) {
                box(17,47,fill,8,WORK_ACCENT);
                box(17,47,fill,1,Paper);
            }
            y=68;
        }
        // One row per nonempty line. Use a uniform line pitch for results.
        unsigned row=0;
        while (*body && y+16<=163) {
            const char *end=strchr(body,'\n');
            size_t n=end?size_t(end-body):strlen(body);
            if (n) {
                char label[128];
                size_t used=n<sizeof label?n:sizeof label-1;
                memcpy(label,body,used);
                label[used]=0;
                bool active=focus>=0 && row==(unsigned)focus;
                if (active) {
                    panel(9,y-2,238,20,WORK_ACCENT);
                    panel(10,y-1,236,18,WORK_FOCUS);
                }
                if (percent>=0) {
                    if (row==2) box(18,y-3,220,1,WORK_EDGE);
                    text(p,16,y,224,label,row<2?Title:Caption,ui::Center);
                } else {
                    text(p,16,y,224,label,active?Selected:Normal);
                }
                y+=focus>=0?24:percent>=0?22:18;
                row++;
            }
            if (!end) break;
            body=end+1;
        }
        shade(0,169,256,23);
        text(p,6,172,244,controls,Title,ui::Center);
    }

    void nameLines(const char *name,int y) {
        char first[256];
        unsigned n=0;
        int width=0;
        while (*name) {
            const char *nextChar=name;
            width+=glyphWidth(nextChar);
            unsigned bytes=nextChar-name;
            if (width>222 || n+bytes>=sizeof first) break;
            memcpy(first+n,name,bytes);
            name=nextChar;
            n+=bytes;
        }
        first[n]=0;
        text(p,16,y,224,first,Title);
        if (*name) text(p,16,y+18,224,name,Title);
    }

    void topScreen(const BrowserView &v,const BrowserActions *actions=nullptr) {
        backdrop(p,art);
        shade(0,0,256,26);
        box(0,0,256,2,WORK_ACCENT);
        text(p,10,6,144,actions?"File actions":"File Browser",Title);
        text(p,156,6,90,v.tabs[v.tab],Caption,ui::Right);
        const auto &item=v.rows[v.selected%BROWSER_ROWS];
        shade(6,35,244,75);
        icon(16,44,item.folder || !item.name,item.marked);
        text(p,38,42,208,!item.name?"Current path":item.folder?"Folder":
             item.marked?"Marked file":"File",Caption);
        nameLines(item.name?item.name:v.path,65);
        shade(6,118,244,68);
        auto hint=[&](int x,int y,const char *key,const char *label) {
            int w=ui::measure(key)+10;
            panel(x,y,w,17,WORK_FOCUS);
            text(p,x,y+1,w,key,Selected,ui::Center);
            text(p,x+w+5,y+1,108-w,label,Normal);
        };
        if (actions) {
            text(p,15,125,226,actions->labels[actions->selected],Title,ui::Center);
            box(18,147,220,1,WORK_EDGE);
            hint(13,156,"A","Select");
            hint(135,156,"B","Back");
            return;
        }
        hint(13,122,"D-pad","Move");
        if (v.tabCount>1) hint(135,122,"L/R",v.retry?"Retry":"Drive");
        else if (item.name && v.opened && !v.readOnly) hint(135,122,"START","New");
        if (item.name) hint(13,143,"A",item.folder?"Open":"Details");
        else if (v.opened && !v.readOnly) hint(13,143,"START","New");
        hint(135,143,"B",v.atRoot?"Exit":"Up");
        if (v.actions) hint(13,164,"X","Actions");
        if (item.name && !item.folder && !v.queued)
            hint(135,164,"SELECT",item.marked?"Unmark":"Mark");
        else hint(135,164,"Y","Exit");
    }
    static int glyphWidth(const char *&s) { return ui::glyph(ui::next(s))[0]; }

    void actionScreen(const BrowserActions &a) {
        backdrop(p,art);
        shade(0,0,256,28);
        box(0,0,256,2,WORK_ACCENT);
        text(p,10,6,154,"Choose an action",Title);
        button(BACK_X,BACK_Y,BACK_W,BACK_H,"Back",false);
        for (unsigned i=0;i<a.count;++i) {
            int y=action_top(a.count)+i*ACTION_STEP;
            bool focus=i==a.selected;
            if (focus) {
                panel(6,y,244,ACTION_H,WORK_ACCENT);
                panel(7,y+1,242,ACTION_H-2,WORK_FOCUS);
                for (int j=0;j<5;++j) {
                    box(233+j,y+5+j,2,2,WORK_ACCENT);
                    box(233+j,y+13-j,2,2,WORK_ACCENT);
                }
            } else shade(6,y,244,ACTION_H);
            text(p,18,y+2,207,a.labels[i],focus?Selected:Normal);
        }
    }

    void bottomScreen(const BrowserView &v) {
        backdrop(p,art);
        int tw=browser_tab_width(v.tabCount);
        for (unsigned i=0;i<v.tabCount;++i)
            button(6+i*tw,TAB_Y,tw-2,TAB_H,v.tabs[i],v.tab==i);
        shade(6,PATH_Y,244,16);
        const auto &selected=v.rows[v.selected%BROWSER_ROWS];
        int pathOffset=selected.name && ui::measure(selected.name)>int(browser_width(v.total)-34)
                     ? ui::measure(v.path)-232 : 0;
        box(12,PATH_Y,232,16,WORK_PANEL);
        text(p,12,PATH_Y,232,v.path,Normal,ui::Left,pathOffset>0?pathOffset:0);
        int w=browser_width(v.total);
        shade(6,ROW_Y,w,ROW_H*BROWSER_ROWS);
        if (!v.total) text(p,6,86,w,v.opened?"Empty folder":"Could not open folder",Normal,ui::Center);
        for(unsigned i=0;i<BROWSER_ROWS;++i) {
            const auto &item=v.rows[i];
            if (!item.name) break;
            int y=ROW_Y+i*ROW_H;
            bool active=i==v.selected%BROWSER_ROWS;
            if (active) {
                panel(6,y,w,ROW_H,WORK_ACCENT);
                panel(7,y+1,w-2,ROW_H-2,WORK_FOCUS);
            }
            icon(13,y+3,item.folder,item.marked);
            text(p,34,y+1,w-34,item.name,active?Selected:Normal,ui::Left,active?0:-1);
        }
        if (v.total>BROWSER_ROWS) {
            unsigned start=v.selected/BROWSER_ROWS*BROWSER_ROWS;
            for(int i=0;i<2;++i) {
                int y=ROW_Y+i*57;
                bool on=i?start+BROWSER_ROWS<v.total:start>0;
                panel(PAGE_X,y,PAGE_W,PAGE_H,WORK_PANEL);
                for(int j=0;j<6;++j) {
                    int line=y+(i?27-j:21+j);
                    box(PAGE_X+11-j,line,2,2,on?WORK_ACCENT:WORK_EDGE);
                    box(PAGE_X+11+j,line,2,2,on?WORK_ACCENT:WORK_EDGE);
                }
            }
        }
        shade(6,151,244,16);
        text(p,12,151,232,v.status,v.queued?Title:Normal);
        const char *buttons[]={"Up","Actions",v.queued?"Paste":"New","Exit"};
        const bool visible[]={!v.atRoot,v.actions,v.opened && !v.readOnly,true};
        for(int i=0;i<4;++i)
            if (visible[i]) button(toolbar[i].x,BAR_Y,toolbar[i].w,BAR_H,buttons[i],i==2 && v.queued);
    }
};
}
