#pragma once
#include "compact-native.inc"

// The DS patcher has already validated the original header, ARM7, worker
// and shim. Check that this exact overlay matches the staged dispatcher.
static bool compact_native(uint8_t *w,const uint8_t *patched,uint8_t *worker,
                           const uint8_t *offsets,bool codes)
{
    enum { READ=0xbd48, FETCH=0xbca8, HEAP_CALL=0x218, LIST=8192-32 };
    _Static_assert(FETCH+sizeof compact_fetch==0xbd10,"status entry");
    _Static_assert(sizeof compact_reserve==0x30,"read entry");
    _Static_assert(0x44+sizeof compact_literals<=0x4e,"erase entry");
    const uint8_t *shim=patched+READ;
    if (xulu_twl_word(w+HEAP_CALL)!=compact_bl(HEAP_CALL,0x5534) ||
        xulu_twl_word(w+0x5534)!=0x1c06b5f8 ||
        xulu_twl_word(shim+0xa0)!=0x027fce00 ||
        xulu_twl_word(shim+0xa8)!=0x027ffe7c ||
        xulu_twl_word(shim+0x1dc)!=0x027ffe40) return false;
    for(unsigned i=0;i<sizeof compact_calls/sizeof *compact_calls;i++) {
        const uint16_t *c=compact_calls[i];
        if (xulu_twl_word(w+c[0])!=compact_bl(c[0],c[1]) ||
            xulu_twl_word(patched+c[0])!=compact_bl(c[0],READ+c[2]))return false;
    }
    // The program occupies 0x1960 bytes. Use only the last 32 bytes of
    // empty padding in the temporary 8 KiB fetch, never the original ROM.
    for(unsigned i=LIST;i<8192;i++) if(worker[i])return false;
    memcpy(worker+LIST,offsets,32);
    uint8_t *dst=w+READ;
    memcpy(dst,shim,0x28c);
    for(unsigned i=0;i<sizeof compact_calls/sizeof *compact_calls;i++) {
        unsigned site=compact_calls[i][0];
        memcpy(w+site,patched+site,4);
    }
    memcpy(w+FETCH,compact_fetch,sizeof compact_fetch);
    memcpy(dst,compact_reserve,sizeof compact_reserve);
    memcpy(dst+0x44,compact_literals,sizeof compact_literals);
    uint32_t installed=codes?0x06038100:0;
    memcpy(dst+0x44,&installed,4);
    uint32_t checksum=xulu_twl_checksum(worker,8192);
    memcpy(w+FETCH+100,&checksum,4);
    uint32_t branch=compact_bl(HEAP_CALL,READ);
    memcpy(w+HEAP_CALL,&branch,4);
    uint16_t to_fetch=0xe000u|(((FETCH-READ-0x8c)/2)&0x7ff);
    memcpy(dst+0x88,&to_fetch,2);
    uint32_t *words=(uint32_t *)dst;
    words[0xa0/4]=0x02fd4000;
    words[0xa8/4]=0x02fd3d00;
    words[0x1dc/4]=0x02fffe40;
    return true;
}
