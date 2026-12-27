#pragma once
#include <stdio.h>
#include <string.h>
#include "../../common/twl-native-boot.h"

// Retail preflight only. A banner can survive a dump missing both programs.
enum dsi_part { DSI_PRESENT, DSI_MISSING, DSI_BLANK, DSI_REPEAT, DSI_IO };
struct dsi_review {
    enum dsi_part arm9i, arm7i;
    bool ntr, nand;
    uint32_t bytes,code;
    uint8_t revision;
};

static inline enum dsi_part dsi_part_check(FILE *f,const uint8_t *h,unsigned at,uint32_t size)
{
    const uint32_t off=xulu_twl_word(h+at), n=xulu_twl_word(h+at+12);
    if (!n || off<0x1000 || off<xulu_twl_word(h+0x84) || off>size || n>size-off)
        return DSI_MISSING;
    // Leave oversized or unsupported memory layouts to the loader.
    if (n>0x1000000) return DSI_PRESENT;
    if (fseek(f,off,SEEK_SET)) return DSI_IO;
    static uint8_t page[4096], block[1024];
    unsigned first=n<sizeof page?n:sizeof page;
    if (fread(page,1,first,f)!=first) return DSI_IO;
    bool blank=page[0]==0 || page[0]==255;
    for(unsigned i=1;blank && i<first;i++) blank=page[i]==page[0];
    // A different block anywhere rules out a tiled page. Compare the
    // partial final block too, so a real tail never looks like padding.
    for(uint32_t pos=first;pos<n;) {
        unsigned count=n-pos<sizeof block?n-pos:sizeof block;
        if (fread(block,1,count,f)!=count) return DSI_IO;
        if (memcmp(page+(pos%sizeof page),block,count)) return DSI_PRESENT;
        pos+=count;
    }
    if (blank) return DSI_BLANK;
    return n>=2*sizeof page ? DSI_REPEAT : DSI_PRESENT;
}

static inline struct dsi_review dsi_review_file(const char *path)
{
    struct dsi_review r={DSI_IO,DSI_IO,false,false,0,0,0};
    FILE *f=fopen(path,"rb");
    if (!f) return r;
    // Keep the staging structure off the small DS stack. Only the header
    // fields used by the two-segment layout check are needed here.
    static struct xulu_twl_staging s;
    struct xulu_twl_segment images[4];
    long end=fseek(f,0,SEEK_END)==0?ftell(f):-1;
    uint8_t *h=s.header;
    if (end>=0x160 && (unsigned long)end<=UINT32_MAX && !fseek(f,0,SEEK_SET)) {
        unsigned count=end<0x1e0?(unsigned)end:0x1e0;
        memset(h,0,0x1e0);
        if (fread(h,1,count,f)==count && (h[18]==2 || h[18]==3)) {
            s.size=r.bytes=(uint32_t)end;
            r.code=xulu_twl_word(h+12);
            r.revision=h[30];
            r.nand=h[0x96] || h[0x97];
            r.ntr=h[18]==2 && xulu_twl_layout(&s,images,false) &&
                xulu_twl_word(h+0x80)<=r.bytes &&
                (images[0].offset+images[0].length<=images[1].offset ||
                 images[1].offset+images[1].length<=images[0].offset);
            r.arm9i=dsi_part_check(f,h,0x1c0,r.bytes);
            r.arm7i=dsi_part_check(f,h,0x1d0,r.bytes);
        }
    }
    if (fclose(f)) r.arm9i=r.arm7i=DSI_IO;
    return r;
}
