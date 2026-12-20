#pragma once
#include "irai-preview.h"
#include "bw-profile.h"
#include <string.h>
#include "irai-preview.inc"

// Match the exact ARM7 image tested in the native heap replay. Use only
// the validated read shim built from the user's own stock menu.
static bool irai_stage(struct xulu_twl_staging *s, const struct xulu_twl_segment *arm,
                       const uint8_t *overlay, int active)
{
    enum { WRAM_SOURCE = 0x644, READ = 0xee40, STUB = 0x320, DENY = 0x1f4 };
    _Static_assert(READ + STUB + sizeof(preview_stub) <= 0xf238, "status overlap");
    const struct bw_profile_info *title=bw_title(s->header+12);
    struct xulu_twl_segment images[4];
    if (!title || !xulu_twl_layout(s,images,true) ||
        arm->offset!=images[1].offset || arm->staging!=images[1].staging ||
        arm->length!=images[1].length || arm->target!=images[1].target ||
        arm->entry!=images[1].entry || active < -1 || active > 1 || s->header[30] ||
        (s->size != 0x10000000 && s->size != 0x0c460000) ||
        xulu_twl_word(s->header+0x210) != 0x0c45d400 ||
        xulu_twl_checksum(s->header,0x1e0) != title->header_hash ||
        arm->target != 0x02380000 || arm->length != 0x28f84 ||
        arm->entry != 0x02380000 ||
        memcmp(s->header,overlay,512)) return false;
    uint8_t *image=(uint8_t *)arm->staging;
    if (xulu_twl_checksum(image,arm->length)!=0xc5798938) return false;
    uint8_t *w=image+WRAM_SOURCE;
    uint8_t *dst=w+READ;
    const unsigned start=BANK_CHUNK+arm->offset%BANK_CHUNK;
    if (arm->length>BANK_BYTES-start) return false;
    const uint8_t *shim=overlay+start+WRAM_SOURCE+READ;
    if (xulu_twl_word(w+0x5e88)!=0xe92d40f8 ||
        xulu_twl_word(shim+0xa0)!=0x027fce00 ||
        xulu_twl_word(shim+0xa8)!=0x027ffe7c ||
        xulu_twl_word(shim+0x1dc)!=0x027ffe40) return false;
    static const uint16_t calls[][2]={
        {0xf4dc,0xee40}, {0xf4f4,0xef64}, {0xf50c,0xeeac}, {0xf524,0xf01c},
        {0xf538,0xf0a4}, {0xf54c,0xf140}, {0xf554,0xf1dc}
    };
    for (unsigned i=0;i<sizeof(calls)/sizeof(*calls);i++) {
        unsigned at=calls[i][0], delta=calls[i][1]-at-8u;
        if (xulu_twl_word(w+at)!=(0xeb000000u | ((delta>>2)&0xffffff))) return false;
    }
    // Validate each pointer before the worker is fetched. The Thumb helper
    // rechecks the fingerprint of all 8192 bytes before applying the delta.
    static const uint16_t targets[]={0x14,0x14,0x14,0x834,0xc,0x34,0x86c,
                                    0x14,0x14,0x834,0x34,0x1c,0x18,4,0xc};
    _Static_assert(IRAI_OFFSETS+sizeof(targets)+2==sizeof(preview_stub),"relocations");
    for(unsigned i=0;i<sizeof(targets)/sizeof(*targets);i++){
        const uint8_t *entry=preview_stub+IRAI_OFFSETS+2*i;
        unsigned offset=entry[0]+256u*entry[1];
        if(!offset || offset>8192-4 || (offset&3) ||
           xulu_twl_word(overlay+512+offset)!=0x027fce00u+targets[i])return false;
    }
#ifdef XULU_IRAI_WRITE
    // Reuse the DS checked-write and range-erase adapters. Their scratch
    // space now lives in the reserved heap below the fetched worker.
    if (xulu_twl_word(shim+0x248)!=0xe28f80d0 || xulu_twl_word(shim+0x2c0))return false;
    memcpy(dst,shim,STUB);
    static const unsigned entries[]={0,0x1fc,0x1fc,0x1f4,0x204,0x20c,0x28};
    for(unsigned i=1;i<sizeof(calls)/sizeof(*calls);++i){
        unsigned at=calls[i][0],delta=READ+entries[i]-at-8u;
        uint32_t ins=0xeb000000u|((delta>>2)&0xffffff);
        if(xulu_twl_word(overlay+start+WRAM_SOURCE+at)!=ins)return false;
        *(uint32_t *)(w+at)=ins;
    }
#else
    // Read remains at the original entry. The other six data commands
    // return an SDK error through the request descriptor, including erase.
    static const uint32_t deny[]={0xe5953000,0xe3a02002,0xe5832000,0xe12fff1e};
    memcpy(dst,shim,DENY);
    memcpy(dst+DENY,deny,sizeof(deny));
    for (unsigned i=1;i<sizeof(calls)/sizeof(*calls);i++) {
        unsigned at=calls[i][0], delta=READ+DENY-at-8u;
        *(uint32_t *)(w+at)=0xeb000000u | ((delta>>2)&0xffffff);
    }
#endif
    memcpy(dst+STUB,preview_stub,sizeof(preview_stub));
    uint32_t *words=(uint32_t *)dst;
#ifdef XULU_IRAI_WRITE
    words[0x248/4]=0xe59f8070;
    words[0x2c0/4]=0x02fd3f00;
#endif
    words[0xa0/4]=0x02fd4000;
    words[0xa8/4]=0x02fd3d00;
    words[0x1dc/4]=0x02fffe40;
    words[(STUB+IRAI_EXPECTED)/4]=xulu_twl_checksum(overlay+512,8192);
    words[(STUB+IRAI_ACTIVE)/4]=active<0?2:(unsigned)active;
    words[(STUB+IRAI_WINDOW)/4]=active<0?0:0x55aa8866;
    uint16_t branch=0xe000u+((STUB+IRAI_FIX-0x8c)/2);
    memcpy(dst+0x88,&branch,2);
    *(uint32_t *)(w+0x5e88)=0xea000000u | ((READ+STUB-0x5e90)>>2);
    s->hashes[1]=xulu_twl_checksum(image,arm->length);
    return true;
}
