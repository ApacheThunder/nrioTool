// Host-only pixel and hit testing. Optional preview writes raw indexed screens.
#include "ui/picker.h"
#include <initializer_list>
#include <cassert>
#include <cstdlib>

static uint8_t frame[256*192];
static uint16_t colors[256];

int main(int argc,char **argv) {
    static uint8_t art[256*192];
    uint16_t pal[256]={};
    if (argc>2) {
        assert(fread(pal,sizeof pal,1,stdin)==1);
        assert(fread(art,sizeof art,1,stdin)==1);
    } else {
        for(unsigned i=0;i<sizeof art;++i) art[i]=i%78;
        for(unsigned i=0;i<78;++i) pal[i]=i*103;
    }
    picker::palette(colors,pal,true);
    for(auto index:art) {
        assert(index<picker::artColors);
        assert(colors[picker::artIndex(index)]==pal[index]);
    }
    if (argc>2) {
        const unsigned count=argc-2;
        assert(count<=picker::rows);
        const char *labels[picker::rows];
        for (unsigned i=0;i<count;i++) labels[i]=argv[i+2];
        picker::render(frame,art,argv[1],labels,{count,0,0},false);
        fwrite(colors,sizeof colors,1,stdout);
        fwrite(frame,sizeof frame,1,stdout);
        return 0;
    }
    const char *labels[picker::rows]={"Check Cart","XuluMenu","XuluDisk Manager","Saves",
                                      "Diagnostics","Recovery","More tools"};
    for (unsigned n=0;n<=24;++n) {
        picker::Layout m{n,0,0};
        for (unsigned i=0;i<(n?n:1);++i) {
            m.selected=i;
            m.reveal();
            picker::render(frame,art,"Utility Menu",labels,m,false);
            for(unsigned y=25;y<170;++y)
                assert(colors[frame[y*256+3]]==pal[art[y*256+3]]);
            if(n>1) {
                unsigned y=m.start()+(m.selected==m.first?picker::step:0)+5;
                assert(frame[y*256+12]==picker::shadeIndex(art[y*256+12]));
            }
            assert(m.hit(7,m.start())==picker::none);
            assert(m.hit(248,m.start())==picker::none);
            assert(m.hit(12,m.start()-1)==picker::none);
            assert(m.hit(12,171)==picker::none);
            for (unsigned r=0;r<picker::rows;++r) {
                unsigned y=m.start()+r*picker::step;
                unsigned expected=m.first+r<n?m.first+r:picker::none;
                assert(m.hit(10,y)==expected && m.hit(247,y+18)==expected);
                assert(m.hit(12,y+19)==picker::none);
                if (expected==i) assert(frame[(y+9)*256+8]==WORK_ACCENT);
            }
            for (bool next:{true,false}) {
                auto page=m;
                page.page(next);
                if (n) assert(page.selected<n && page.selected-page.first<picker::rows);
            }
        }
    }
    for (unsigned bank=0;bank<16;bank++) assert(colors[bank*16+15]==0);
    picker::palette(colors,pal,false);
    picker::backdrop(frame,art);
    for (unsigned i=0;i<sizeof art;++i) assert(colors[frame[i]]==pal[art[i]]);
    for (unsigned bank=0;bank<16;bank++) assert(colors[bank*16+15]==0);
    for (const char *label:{"Install XuluMenu (file)","Review / verify (read only)",
                            "Force restore boot region","Quick Format 32 KiB (test)",
                            "Review Quick Format 64 KiB","Quick Format 64 KiB","Full Format 64 KiB"})
        assert(ui::measure(label)<=209);
    puts("PASS 0-24 items, focus bounds, touch gaps, paging, labels and console palette");
}
