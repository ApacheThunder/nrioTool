// Keep paired FAT16 entries in sync for libfat file operations. Raw sector
// tools (including repair and undo) must address each copy independently.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

struct nrio_fat_pair { uint32_t start, length; };
static inline unsigned pair16(const uint8_t *p) { return p[0]|((unsigned)p[1]<<8); }
static inline uint32_t pair32(const uint8_t *p) { return pair16(p)|((uint32_t)pair16(p+2)<<16); }

static inline void nrio_pair_detect(struct nrio_fat_pair *pair,const uint8_t *b,uint32_t capacity)
{
    pair->start=pair->length=0;
    unsigned spc=b[13],root=pair16(b+17),fat=pair16(b+22),first=pair16(b+14);
    uint32_t total=pair16(b+19)?pair16(b+19):pair32(b+32);
    uint32_t data=first+fat*2+(root+15)/16;
    if (b[16]!=2 || !spc || spc>128 || (spc&(spc-1)) || !first || !root || !fat ||
        pair16(b+11)!=512 || pair16(b+510)!=0xaa55 || total>capacity || total<=data ||
        (pair16(b+19)&&pair32(b+32))) return;
    uint32_t clusters=(total-data)/spc;
    if (clusters<4085 || clusters>=65525 || clusters+2>fat*256u) return;
    pair->start=first;
    pair->length=fat;
}

typedef bool (*nrio_pair_reader)(uint32_t,uint32_t,void*);
typedef bool (*nrio_pair_writer)(uint32_t,uint32_t,const void*);
static inline bool nrio_pair_write(const struct nrio_fat_pair *pair,uint32_t sector,
        uint32_t count,const void *src,nrio_pair_reader readfn,nrio_pair_writer writefn)
{
    if (!src || !count || count>UINT32_MAX-sector) return false;
    if (!pair->length || sector>=pair->start+pair->length || sector+count<=pair->start)
        return writefn(sector,count,src);
    // Static buffers avoid consuming the small ARM9 stack. DLDI is serialized.
    static uint32_t primary[128],secondary[128];
    const uint8_t *data=(const uint8_t *)src;
    for (; count; --count,++sector,data+=512) {
        bool changed=false;
        if (sector>=pair->start && sector<pair->start+pair->length) {
            if (!readfn(sector,1,primary) || !readfn(sector+pair->length,1,secondary)) return false;
            for (unsigned i=0;i<512;i+=2) {
                unsigned old=pair16((const uint8_t*)primary+i),next=pair16(data+i);
                uint8_t *dest=(uint8_t*)secondary+i;
                unsigned other=pair16(dest);
                if (old==next || other==next) continue;
                // Never resolve a pre-existing disagreement by guessing.
                if (other && other!=old) return false;
                memcpy(dest,data+i,2);
                changed=true;
            }
        }
        if (!writefn(sector,1,data)) return false;
        if (changed && !writefn(sector+pair->length,1,secondary)) return false;
    }
    return true;
}
