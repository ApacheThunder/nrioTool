#pragma once
#include "irai-preview.h"
#ifdef XULU_MENU
#include "../../../common/ar.h"
#include "twl-reserve.inc"
#endif
#include "bw-profile.h"
#include "../../../dual/profiles.h"
#include "sdk5-layout.h"
#include <string.h>
#include "irai-preview.inc"
#ifdef XULU_IRAI_WRITE
#include "compact-native.h"
#endif

// Select the adapter by executable layout and validate the stock shim.
static bool irai_stage(struct xulu_twl_staging *s, const struct xulu_twl_segment *arm,
                       uint8_t *overlay, int active)
{
    enum { STUB = 0x320, DENY = 0x1f4 };
    _Static_assert(STUB + sizeof(preview_stub) <= 0x3f8, "status overlap");
    uint32_t used=xulu_twl_word(s->header+0x210);
    if (s->header[0x96] || s->header[0x97] || s->size>0x20000000 ||
        (s->size>0x10000000 && (!dual_lookup(xulu_twl_word(s->header+12)) ||
            s->header[18]!=2 || s->header[20]!=12 || s->header[30])) ||
        used>s->size || (s->header[20]<=11 && s->size>(0x20000u<<s->header[20]))) return false;
    struct xulu_twl_segment images[4];
    if (!xulu_twl_layout(s,images,true) ||
        arm->offset!=images[1].offset || arm->staging!=images[1].staging ||
        arm->length!=images[1].length || arm->target!=images[1].target ||
        arm->entry!=images[1].entry || active < -1 || active > 1 ||
        arm->target != 0x02380000 ||
        arm->entry != 0x02380000 ||
        memcmp(s->header,overlay,512)) return false;
    uint8_t *image=(uint8_t *)arm->staging;
    const struct sdk5_layout *layout=sdk5_layout_for(image,arm->length);
    bool compact=false;
#ifdef XULU_IRAI_WRITE
    compact=active==-1 && sdk5_compact_bank(s->header,image,arm->length);
#endif
    if (!layout && !compact) return false;
    unsigned shift=compact?0:layout->startup_shift;
    // The larger static ARM7i section would overwrite the normal worker.
    // Keep AR at its linked address and place this worker above that page.
    const unsigned WRAM_SOURCE=0x644u+shift;
    const bool high=!compact && (layout->descriptor_r4 || shift);
    const uint32_t worker=high?0x02fd8000:0x02fd4000;
    const uint32_t flag=worker-0x300;
    // The compact arena hook always leaves the AR page clear.
    uint32_t low=flag, limit=compact?0x02fd7000:worker+8192;
    if (!compact && (arm->length < WRAM_SOURCE+layout->wram || layout->read+0x400>layout->wram ||
        layout->dispatch+0x7c>layout->wram || layout->heap+4>layout->wram)) return false;
#ifdef XULU_MENU
    const bool codes=ar_native && ar_selected.count;
    if (codes) {
        if (ar_selected.count>AR_LINES || ar_selected.site!=0x178u+shift ||
            xulu_twl_word(image+0x174+shift)!=0x0380fffc ||
            xulu_twl_word(image+0x178+shift)!=ar_selected.original ||
            ar_selected.original<0x037f8000 || ar_selected.original>=0x03810000)
            return false;
        if (high) low=AR_TWL_BASE;
        else limit=AR_TWL_BASE+0x1000;
    }
#elif defined(XULU_IRAI_WRITE)
    const bool codes=false;
#endif
    if (!sdk5_relocation_space(image+shift,&images[3],
        (const uint8_t *)(uintptr_t)images[3].staging,low)) return false;
    // The fetched worker, scratch buffer and flag cannot overlap a staged image.
    for (unsigned i=0;i<4;i++)
        if (images[i].target<limit && images[i].target+images[i].length>low) return false;
    uint8_t *w=image+WRAM_SOURCE;
    const unsigned start=BANK_CHUNK+arm->offset%BANK_CHUNK;
    if (arm->length>BANK_BYTES-start) return false;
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
    if (compact) {
        if (!compact_native(w,overlay+start+WRAM_SOURCE,overlay+512,
                            preview_stub+IRAI_OFFSETS,codes))return false;
        s->hashes[1]=xulu_twl_checksum(image,arm->length);
        return true;
    }
#endif
    const unsigned READ=layout->read, heap=layout->heap;
    uint8_t *dst=w+READ;
    const uint8_t *shim=overlay+start+WRAM_SOURCE+READ;
    if (xulu_twl_word(w+heap)!=0xe92d40f8 ||
        xulu_twl_word(shim+0xa0)!=0x027fce00 ||
        xulu_twl_word(shim+0xa8)!=0x027ffe7c ||
        xulu_twl_word(shim+0x1dc)!=0x027ffe40) return false;
    for (unsigned i=0;i<sizeof sdk5_calls/sizeof sdk5_calls[0];++i) {
        unsigned at=layout->dispatch+sdk5_calls[i].site;
        if (xulu_twl_word(w+at)!=sdk5_call_word(layout,i,false) ||
            xulu_twl_word(overlay+start+WRAM_SOURCE+at)!=sdk5_call_word(layout,i,true)) return false;
    }
#ifdef XULU_IRAI_WRITE
    // Reuse the DS checked-write and range-erase adapters. Their scratch
    // space now lives in the reserved heap below the fetched worker.
    if (xulu_twl_word(shim+0x248)!=0xe28f80d0 || xulu_twl_word(shim+0x2c0))return false;
    memcpy(dst,shim,STUB);
    for(unsigned i=1;i<sizeof sdk5_calls/sizeof sdk5_calls[0];++i)
        *(uint32_t *)(w+layout->dispatch+sdk5_calls[i].site)=sdk5_call_word(layout,i,true);
#else
    // Read remains at the original entry. The other six data commands
    // return an SDK error through the request descriptor, including erase.
    static const uint32_t deny[]={0xe5953000,0xe3a02002,0xe5832000,0xe12fff1e};
    memcpy(dst,shim,DENY);
    memcpy(dst+DENY,deny,sizeof(deny));
    for (unsigned i=1;i<sizeof sdk5_calls/sizeof sdk5_calls[0];i++) {
        unsigned at=layout->dispatch+sdk5_calls[i].site, delta=READ+DENY-at-8u;
        *(uint32_t *)(w+at)=0xeb000000u | ((delta>>2)&0xffffff);
    }
#endif
    memcpy(dst+STUB,high?preview_high:preview_stub,sizeof(preview_stub));
    uint32_t *words=(uint32_t *)dst;
#ifdef XULU_MENU
    if (codes) {
        _Static_assert(sizeof(twl_reserve)==IRAI_FIX, "Preserve the save worker adapter");
        memcpy(dst+STUB,high?twl_high:twl_reserve,sizeof(twl_reserve));
        words[(STUB+0x34)/4]=0x037f8000+heap+4;
    } else
#endif
        words[(STUB+IRAI_HEAP_RETURN)/4]=0x037f8000+heap+4;
    words[(STUB+IRAI_READ_RETURN)/4]=0x037f8000+READ+0x8f;
#ifdef XULU_IRAI_WRITE
    words[0x248/4]=0xe59f8070;
    words[0x2c0/4]=worker-0x100;
#endif
    words[0xa0/4]=worker;
    words[0xa8/4]=flag;
    words[0x1dc/4]=0x02fffe40;
    words[(STUB+IRAI_EXPECTED)/4]=xulu_twl_checksum(overlay+512,8192);
    words[(STUB+IRAI_ACTIVE)/4]=active<0?2:(unsigned)active;
    words[(STUB+IRAI_WINDOW)/4]=active<0?0:0x55aa8866;
    uint16_t branch=0xe000u+((STUB+IRAI_FIX-0x8c)/2);
    memcpy(dst+0x88,&branch,2);
    *(uint32_t *)(w+heap)=0xea000000u | ((READ+STUB-heap-8)>>2);
    s->hashes[1]=xulu_twl_checksum(image,arm->length);
    return true;
}
