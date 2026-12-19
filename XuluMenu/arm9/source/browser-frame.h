#pragma once
#include "browser-view.h"

namespace browser {
// Never expose the intermediate background, selection or text to scanout.
// Keep identical, word-aligned strips for both displays and send top rows first.
struct Frame : View {
    static constexpr int lines=16, strips=height/lines, words=width*lines;
    static constexpr unsigned all=(1u<<strips)-1;
    static_assert(height%lines==0 && 2*strips<=32);
    alignas(4) Pixel upper[pixels],lower[pixels];
    // The last transfer strip belongs to the controls. Save the rendered
    // pixels so custom skin colors and menu-specific hints return exactly.
    static constexpr unsigned noticeDuration=150;
    unsigned noticeFrames=0;
    Pixel savedFooter[words];
    void notice(const char *message) {
        Pixel *footer=lower+pixels-words;
        if (!noticeFrames) memcpy(savedFooter,footer,sizeof(savedFooter));
        noticeFrames=noticeDuration;
        rect(lower,0,height-lines,width,lines,navy);
        ui::label(lower,4,height-lines,248,message,gold,ui::Center);
    }
    unsigned tickNotice() {
        if (!noticeFrames || --noticeFrames) return 0;
        memcpy(lower+pixels-words,savedFooter,sizeof(savedFooter));
        return 1u<<(2*strips-1);
    }
    Picker picker{},origin{},target{};
    static constexpr int paneWidth=248, paneHeight=rows*rowStep;
    Pixel oldIcon[64*64], previousPage[paneWidth*paneHeight], nextPage[paneWidth*paneHeight];
    int directorySize=0,lastIndex=-1, direction=0, weight=0, nameTravel=0, age=0, nameOffset=0;

    void transition() {
        // Always blend from the captured frame, never from the last blend.
        previewIcon();
        if (step<duration) {
            for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
                Pixel &dst=upper[(30+y)*width+96+x];
                dst=ui::blend(oldIcon[y*64+x],dst,weight>>4);
            }
        }
        if (!direction) return;
        int shift=(paneWidth*weight+128)/256;
        for (int y=0;y<paneHeight;++y) {
            auto dst=lower+(rowTop+y)*width;
            auto old=previousPage+y*paneWidth, next=nextPage+y*paneWidth;
            int keep=paneWidth-shift;
            if (direction>0) {
                memcpy(dst,old+shift,keep*2);
                memcpy(dst+keep,next,shift*2);
            } else {
                memcpy(dst,next+keep,shift*2);
                memcpy(dst+shift,old,keep*2);
            }
        }
        if (step==duration) direction=0;
    }

    void moveName(int offset) {
        nameBackground();
        ui::marquee(top,8,nameY,240,labels[active],offset,skin.colors[Message]);
        nameOffset=offset;
    }
    // The directory owns these strings until it is changed and recomposed.
    const char *labels[rows]={};
    static constexpr int duration=3;
    int step=duration;

    void advance() {
        // Reach the target in three presentations, easing into the stop.
        static constexpr int weights[duration]={96,208,256};
        const int w=weight=weights[step++];
        glow=(256-w)/32;
        picker.y=(origin.y*(256-w)+target.y*w+128)/256;
        picker.thumb=(origin.thumb*(256-w)+target.thumb*w+128)/256;
    }
    Frame() { top=upper; bottom=lower; }

    void compose(const char *path,const char *names[],int index,int total,
                 uint32_t size,time_t stamp,bool slide=false) {
        noticeFrames=0;
        bool pageChange=slide && lastIndex>=0 && count && lastIndex/rows!=index/rows;
        if (pageChange) skin.flip();
        slide=slide && motion && lastIndex>=0 && count && index!=lastIndex;
        direction=slide && pageChange ? (index>lastIndex?1:-1) : 0;
        if (slide) {
            for (int y=0;y<64;++y) memcpy(oldIcon+y*64,upper+(30+y)*width+96,128);
            if (direction) for (int y=0;y<paneHeight;++y)
                memcpy(previousPage+y*paneWidth,lower+(rowTop+y)*width,paneWidth*2);
        }
        directorySize=total;
        lastIndex=index;
        active=index%rows;
        age=nameOffset=glow=0;
        nameTravel=count?ui::measure(names[active])-240:0;
        for (int i=0;i<count;++i) labels[i]=names[i];
        target=Picker::position(active,index,total);
        if (slide && picker.size==target.size) {
            origin=picker;
            if (direction) origin.y=target.y;
            step=0;
            advance();
        } else {
            picker=target;
            step=duration;
        }
        fileBytes=size;
        now=stamp;
        memcpy(upper,skin.top,sizeof(upper));
        memcpy(lower,skin.desktop,sizeof(lower));
        detail(total?names[active]:"");
        // Draw an incoming page only once, already at its final color.
        if (direction) glow=0;
        list(path,names,index-active,total,&picker);
        if (step<duration) {
            if (direction) {
                for (int y=0;y<paneHeight;++y)
                    memcpy(nextPage+y*paneWidth,lower+(rowTop+y)*width,paneWidth*2);
            }
            transition();
        }
    }

    static constexpr unsigned span(int y,int h) {
        return ((1u<<((y+h+lines-1)/lines))-1) & ~((1u<<(y/lines))-1);
    }
    unsigned tick(time_t stamp) {
        unsigned changed=motion && !direction?animate(picker.y==target.y):0, dirty=tickNotice();
        for (int i=0;i<count;++i) if (changed&(1u<<i)) {
            dirty |= span(rowTop+i*rowStep+3,32)<<strips;
            if (i==active) dirty |= span(30,64);
        }
        if (step<duration) {
            const Picker previous=picker;
            advance();
            bool redraw=!direction;
            transition();
            dirty|=span(30,64);
            if (!redraw) dirty|=span(rowTop,paneHeight)<<strips;
            if (redraw) {
                const int lo=previous.y<picker.y?previous.y:picker.y;
                const int hi=previous.y>picker.y?previous.y:picker.y;
                const int first=(lo-rowTop)/rowStep;
                const int last=(hi+rowHeight-1-rowTop)/rowStep;
                const int y=rowTop+first*rowStep;
                const int h=(last-first+1)*rowStep;
                memcpy(lower+y*width,skin.desktop+y*width,h*width*sizeof(Pixel));
                drawRows(labels,picker.y,first,last);
                dirty|=span(y,h)<<strips;
            }
            scrollbar(picker);
            if (picker.size) {
                const int y=previous.thumb<picker.thumb?previous.thumb:picker.thumb;
                const int end=previous.thumb>picker.thumb?previous.thumb:picker.thumb;
                dirty|=span(y,end-y+picker.size)<<strips;
            }
        }
        if (motion && nameTravel>0 && ++age>=60) {
            int t=age-60;
            int offset=t<=nameTravel?t:t<=nameTravel+45?nameTravel:2*nameTravel+45-t;
            if (offset<=0 && t) { age=0; offset=0; }
            if (offset!=nameOffset || t==0) {
                moveName(offset);
                dirty|=span(nameY,ui::lineHeight);
            }
        }
        if (stamp!=now) {
            clockBar(stamp);
            dirty |= span(0,16);
        }
        return dirty;
    }
    template<class Transfer> void transfer(unsigned dirty,Transfer copy) const {
        for (int i=0;i<strips;++i) {
            int at=i*words;
            if (dirty&(1u<<i)) copy(false,at,upper+at,words*sizeof(Pixel));
            if (dirty&(1u<<(strips+i))) copy(true,at,lower+at,words*sizeof(Pixel));
        }
    }
};
}
