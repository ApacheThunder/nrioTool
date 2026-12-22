#pragma once
#include "browser-art.h"
#include "browser-info.h"
#include "ui-font.h"

namespace browser {
constexpr int rowTop=18, rowStep=39, rowHeight=38, trackHeight=154;
constexpr int titlePadding=6, titleCenter=136;
struct Picker {
    int y, thumb, size;
    static Picker position(int row,int index,int total) {
        Picker p={rowTop+row*rowStep,rowTop,0};
        if (total>rows) {
            p.size=(trackHeight*rows+total/2)/total;
            if (p.size<5) p.size=5;
            const int last=total-1;
            p.thumb+=((trackHeight-p.size)*index+last/2)/last;
        }
        return p;
    }
};
struct View {
    Skin skin;
    Banner entries[rows];
    Banner icons[3]{};
    // Keep entry metadata independent of the artwork, including during preview.
    int overrideFor(int row) const {
        const Banner &b=entries[row];
        if (b.valid) return -1;
        int k=b.folder?0:(b.damaged && icons[2].valid?2:1);
        return icons[k].valid?k:-1;
    }
    const Banner &artwork(int row) const {
        int k=overrideFor(row);
        return k<0?entries[row]:icons[k];
    }
    Pixel *top, *bottom;
    int active=0, count=0, nameY=0;
    uint64_t freeBytes=unknownSpace;
    uint32_t fileBytes=0;
    time_t now=0;
    unsigned clockFrames=0;
    bool twelve=false, motion=true;
    unsigned battery=0, stars=0, dsOverrides=0, glow=0;
    const char *modeHint=nullptr;
    const char *profile=nullptr;
    char saveSize[16]={};

    static void rect(Pixel *screen,int x,int y,int w,int h,Pixel color) {
        for (int j=y;j<y+h;++j)
            for (int i=x;i<x+w;++i) screen[j*width+i]=color;
    }
    static Pixel tinted(Pixel background,Pixel ink) {
        return 0x8000+((background&0x7bde)>>1)+((ink&0x7bde)>>1);
    }
    void panel(Pixel *dst,const Pixel *src,int x,int y,int w,int h,
               Pixel add,Pixel subtract=0) {
        for (int j=y;j<y+h;++j) for (int i=x;i<x+w;++i) {
            int at=j*width+i;
            dst[at]=shade(src[at],add,subtract);
        }
    }
    // Always blend against the pristine skin. Clock and marquee refreshes
    // must not darken a panel each time they repaint it.
    void topPanel(int x,int y,int w,int h,Pixel tint) {
        for (int j=y;j<y+h;++j) for (int i=x;i<x+w;++i) {
            const int at=j*width+i;
            top[at]=ui::blend(skin.top[at],tint,10);
        }
    }
    void nameBackground() {
        if (!skin.legacy) topPanel(8,nameY,240,ui::lineHeight,skin.colors[Head]);
        else for (int y=nameY;y<nameY+ui::lineHeight;++y)
            memcpy(top+y*width+8,skin.top+y*width+8,240*sizeof(Pixel));
    }
    void bar(Pixel *dst,int x,int y,Color first,int h=16) {
        const Pixel *c=skin.colors;
        if (skin.legacy)
            panel(dst,dst==top?skin.top:skin.desktop,x,y,width-x,h,c[first],c[first+1]);
        else if (dst==top) topPanel(x,y,width-x,h,c[first]);
        else rect(dst,x,y,width-x,h,c[first]);
    }
    Pixel ink(Color role) const {
        return skin.colors[skin.legacy?Message:role];
    }
    void center(int y,const char *s,Pixel color) const {
        ui::label(top,8,y,240,s,color,ui::Center);
    }
    // Reconstruct the pixels behind every frame from the original skin.
    // A transparent texel can uncover four different pixels in the preview.
    void rowIcon(int row,bool backgroundReady=false,bool settled=true) {
        const Banner &art=artwork(row);
        Pixel ink=settled && row==active?skin.colors[Box]:navy;
        for (int j=0;j<32;++j) {
            int at=(rowTop+row*rowStep+3+j)*width+11;
            for (int i=0;i<32;++i,++at) {
                Pixel p=art.pixel(i,j);
                if (p!=transparent) bottom[at]=p;
                else if (!backgroundReady) bottom[at]=skin.legacy?skin.desktop[at]:tinted(skin.desktop[at],ink);
            }
        }
    }
    void previewIcon() {
        const Banner &art=artwork(active);
        for (int j=0;j<32;++j) {
            int at=(30+2*j)*width+96;
            for (int i=0;i<32;++i,at+=2) {
                Pixel p=art.pixel(i,j);
                if (p==transparent) {
                    top[at]=skin.top[at];
                    top[at+1]=skin.top[at+1];
                    top[at+width]=skin.top[at+width];
                    top[at+width+1]=skin.top[at+width+1];
                } else {
                    top[at]=top[at+1]=top[at+width]=top[at+width+1]=p;
                }
            }
        }
    }
    unsigned animate(bool settled=true) {
        unsigned changed=0;
        // A shared animation advances once per frame, regardless of row count.
        bool advanced[3];
        for (int k=0;k<3;++k) advanced[k]=icons[k].tick();
        for (int i=0;i<count;++i) {
            int k=overrideFor(i);
            if (!(k<0?entries[i].tick():advanced[k])) continue;
            changed|=1u<<i;
            rowIcon(i,false,settled);
            if (i==active) previewIcon();
        }
        return changed;
    }
    void clockBar(time_t stamp) {
        now=stamp;
        char stampText[20];
        formatClock(stampText,stamp,twelve);
        bar(top,72,0,Head);
        if (battery && battery!=255) {
            Pixel inkColor=ink(HeadText);
            unsigned level=battery&15;
            Pixel col=battery&128?rgb(8,31,16):level<=3?rgb(31,10,7):inkColor;
            rect(top,75,3,17,10,inkColor);
            rect(top,92,6,2,4,inkColor);
            rect(top,76,4,15,8,navy);
            rect(top,77,5,(level*13+14)/15,6,col);
            if (battery&128) {
                // Contrast the bolt against a full bar as well as an empty one.
                rect(top,80,4,8,8,navy);
                for (int y=0;y<8;++y) {
                    static const unsigned char left[]={4,3,2,1,1,4,3,2};
                    rect(top,80+left[y],y+4,y==3 || y==4 ? 6 : 2,1,rgb(31,27,5));
                }
            }
        }
        ui::label(top,97,0,155,stampText,ink(HeadText),ui::Right);
    }
    void saveInfo() {
        const Pixel *c=skin.colors;
        if (profile) {
            ui::label(top,2,44,92,"Save type",ink(HeadText),ui::Center);
            ui::label(top,2,60,92,profile,c[Message],ui::Center);
            ui::label(top,162,44,92,"On disk",ink(HeadText),ui::Center);
            ui::label(top,162,60,92,saveSize,c[Message],ui::Center);
        }
    }
    void detail(const char *name) {
        const Pixel *c=skin.colors;
        bar(top,0,0,Head);
        ui::label(top,5,0,67,"XuluMenu",ink(HeadText));
        clockBar(now);
        bar(top,0,176,Foot);
        char size[16],freeSpace[16],line[24];
        formatBytes(freeSpace,freeBytes);
        snprintf(line,sizeof(line),"Free  %s",freeSpace);
        ui::label(top,130,176,118,line,ink(FootText),ui::Right);
        if (count && !entries[active].folder) {
            formatBytes(size,fileBytes);
            snprintf(line,sizeof(line),"Size  %s",size);
            ui::label(top,8,176,118,line,ink(FootText));
        } else ui::label(top,8,176,118,count?"Directory":"Empty",ink(FootText));
        if (!count) { center(132,"No launchable files",c[Message]); return; }
        const Banner &b=entries[active];
        previewIcon();
        saveInfo();
        // Fit the filename plus the actual nonempty lines into the gap
        // between the 64-pixel icon and footer, including the moving name.
        int lines=1;
        if (b.valid) for (const auto &line:b.title) lines+=line[0]!=0;
        if (!b.valid) ++lines;
        nameY=titleCenter-lines*ui::lineHeight/2;
        if (!skin.legacy) {
            const int y=nameY-titlePadding;
            topPanel(4,y,248,lines*ui::lineHeight+2*titlePadding,c[Head]);
            rect(top,4,y,248,1,c[Accent]);
        }
        center(nameY,name,c[Message]);
        int y=nameY;
        if (b.valid) {
            for (const auto &line:b.title)
                if (line[0]) center(y+=ui::lineHeight,line,c[Message]);
        } else center(y+ui::lineHeight,b.fallback(),c[Message]);
    }
    void list(const char *path,const char *names[],int start,int total,const Picker *moving=nullptr) {
        const Pixel *c=skin.colors;
        bar(bottom,0,0,Head);
        const int index=start+active;
        char pos[24];
        snprintf(pos,sizeof(pos),"%d/%d",count?index+1:0,total);
        int digits=ui::measure(pos), room=232-digits;
        int length=ui::measure(path);
        if (length>room) {
            int dots=ui::measure("…");
            ui::label(bottom,8,0,dots,"…",ink(HeadText));
            room-=dots;
            while (*path && length>room) length-=ui::glyph(ui::next(path))[0];
        }
        ui::label(bottom,240-digits-room,0,room,path,ink(HeadText));
        ui::label(bottom,248-digits,0,digits,pos,ink(HeadText));
        bar(bottom,0,176,Foot);
        ui::label(bottom,4,176,248,modeHint?modeHint:"A Open  B Back  X Info  R Saves  Y *",ink(FootText),ui::Center);
        if (!count) ui::label(bottom,8,88,240,"No launchable files",c[Message],ui::Center);
        const Picker posNow=moving?*moving:Picker::position(active,index,total);
        if (count) drawRows(names,posNow.y,0,rows-1);
        scrollbar(posNow);
    }

    void scrollbar(const Picker &p) {
        const Pixel *c=skin.colors;
        if (skin.legacy) {
            panel(bottom,skin.desktop,248,rowTop,7,trackHeight,c[Track],c[Thumb]);
            if (p.size) panel(bottom,bottom,249,p.thumb,5,p.size,c[Accent]);
        } else {
            rect(bottom,249,rowTop,4,trackHeight,c[Track]);
            if (p.size) rect(bottom,249,p.thumb,4,p.size,c[Thumb]);
        }
        if (glow && p.size) {
            for (int y=p.thumb;y<p.thumb+p.size;++y) for (int x=249;x<253;++x) {
                Pixel &p=bottom[y*width+x];
                p=ui::blend(p,white,glow);
            }
        }
    }

    // Draw the sliding plate before the foreground so its edges never cut
    // through the labels or banner icons while crossing a row.
    void drawRows(const char *names[],int focus,int first,int last) {
        const Pixel *c=skin.colors;
        if (!skin.legacy) {
            for (int y=rowTop+first*rowStep;y<rowTop+(last+1)*rowStep;++y) {
                bool inside=y>=focus && y<focus+rowHeight;
                if (!inside && (y>=rowTop+count*rowStep || (y-rowTop)%rowStep==rowHeight)) continue;
                Pixel fill=inside?ui::blend(c[Box],white,glow/2):navy;
                const Pixel *src=skin.desktop+y*width;
                Pixel *dst=bottom+y*width;
                for (int x=5;x<=245;++x) dst[x]=tinted(src[x],fill);
            }
        }
        auto edge=[&](int x,int y,int w,int h) {
            if (skin.legacy) panel(bottom,skin.desktop,x,y,w,h,ui::blend(c[Box],white,glow));
            else rect(bottom,x,y,w,h,ui::blend(c[Accent],white,glow));
        };
        constexpr int left=5, boxWidth=241;
        const int side=skin.legacy?2:3;
        edge(left,focus,boxWidth,1);
        edge(left,focus+rowHeight-1,boxWidth,1);
        edge(left,focus,side,rowHeight);
        edge(left+boxWidth-side,focus,side,rowHeight);
        for (int i=first;i<count && i<=last;++i) {
            int y=rowTop+i*rowStep;
            const Banner &b=entries[i];
            rowIcon(i,true);
            const char *title=b.title[0][0]?b.title[0]:names[i];
            const char *sub=b.title[0][0]?names[i]:b.fallback();
            bool star=stars&(1u<<i);
            if (star) {
                static const unsigned shape[]={16,16,56,511,254,124,124,238,130};
                for (int j=0;j<9;++j) for (int k=0;k<9;++k)
                    if (shape[j]&(1u<<k)) bottom[(y+7+j)*width+230+k]=gold;
            }
            ui::label(bottom,51,y+3,star?177:190,title,c[Message]);
            const bool forced=b.unit==2 && (dsOverrides&(1u<<i));
            const char *system=forced?"NDS":b.platform();
            int room=190;
            if (system) {
                int w=ui::measure(system);
                room-=w+8;
                if (forced) {
                    // Keep a contrasting inset badge clear of the picker edges.
                    room-=6;
                    rect(bottom,235-w,y+20,w+6,14,gold);
                    rect(bottom,236-w,y+19,w+4,16,gold);
                    ui::label(bottom,238-w,y+19,w,system,navy);
                } else ui::label(bottom,241-w,y+19,w,system,skin.legacy?c[Message]:ice);
            }
            ui::label(bottom,51,y+19,room,sub,skin.legacy?c[Message]:(i==active?white:ice));
        }
    }
};
}
