#pragma once
#include <stdint.h>
#include <string.h>
#include "../../../common/twl-native-boot.h"
#include <stdbool.h>

// WRAM-relative offsets. A release byte in the SDK version word may
// differ even when the complete startup, heap and save code is identical.
struct sdk5_layout {
    uint32_t length, normalized, read, heap, dispatch, wram;
    bool descriptor_r4;
    uint8_t startup_shift;
};

// Compact Thumb dispatchers share the relocation format only. They
// must never be passed to the ARM 4 Mbit save or cheat adapters.
static inline bool sdk5_compact_startup(const uint8_t *arm,uint32_t length)
{
    if (length!=0x22b40 && length!=0x22bcc) return false;
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<length;i++)
        hash=(hash^(i==0x5ec?0:arm[i]))*16777619u;
    return length==0x22bcc ? hash==0x4b2de807u :
        hash==0x77bb4a5du || hash==0xaa25a985u;
}

// Only the verified VDEE revision uses the compact bank adapter. The
// relocation list is separate and must also pass the native range checks.
static inline bool sdk5_compact_bank(const uint8_t *header,const uint8_t *arm,uint32_t n)
{
    return n==0x22b40 && header[18]==2 && !header[30] &&
        xulu_twl_word(header+12)==0x45454456 && xulu_twl_checksum(header,512)==0xceddeba8 &&
        xulu_twl_checksum(arm,n)==0x97ed9094;
}

static inline uint32_t compact_bl(unsigned from,unsigned to)
{
    unsigned d=to-from-4;
    return 0xf000u | ((d>>12)&2047) | ((0xf800u | ((d>>1)&2047))<<16);
}

static const uint16_t compact_calls[][3]={
    {0xc1d4,0xbd48,0x30}, {0xc1e2,0xbe0c,0x210}, {0xc1f0,0xbd8c,0x210},
    {0xc1fe,0xbe8c,0x248}, {0xc20a,0xbee8,0x1f4}, {0xc216,0xbf48,0x1f8},
    {0xc21c,0xbfa8,0x62}
};

static inline const struct sdk5_layout *sdk5_layout_for(const uint8_t *arm,uint32_t length)
{
    static const struct sdk5_layout layouts[]={
        {0x28f84,0xcf1479a4,0xee40,0x5e88,0xf4dc,0x11414,false,0},
        {0x2909c,0x52b1f379,0xeea4,0x5ee4,0xf540,0x1152c,false,0},
        {0x2909c,0x34d7b1f7,0xeea4,0x5ee4,0xf540,0x1152c,false,0},
        {0x2914c,0xa5f76744,0xeef4,0x5ee4,0xf5d0,0x115dc,false,0},
        {0x29164,0x7a56e5db,0xeef4,0x5ee4,0xf5d0,0x115dc,false,0},
        {0x28f84,0xd9ba6a18,0xee40,0x5e88,0xf4dc,0x11414,false,0},
        // Earlier dispatcher uses [r4] and its last three targets move by 8.
        {0x2a318,0xc7b43f45,0xf554,0x6130,0xfc20,0x11cd0,true,0},
        {0x2a2ec,0x38fe53b9,0xf538,0x6144,0xfc04,0x11cb4,true,0},
        // Extended startup moves both relocation tables and the IRQ literal.
        {0x2af18,0x729dbc16,0xf658,0x63a0,0xfcf4,0x11fb4,false,0x2c},
    };
    uint32_t hash=2166136261u;
    bool computed=false;
    for (unsigned i=0;i<sizeof layouts/sizeof layouts[0];i++) {
        const struct sdk5_layout *p=layouts+i;
        if (length!=p->length) continue;
        if (!computed) {
            for (unsigned k=0;k<length;k++)
                hash=(hash^((!p->startup_shift && k==0x5ec)?0:arm[k]))*16777619u;
            computed=true;
        }
        if (hash==p->normalized) return p;
    }
    return 0;
}
struct sdk5_call { uint16_t site, target, entry; };
static const struct sdk5_call sdk5_calls[]={
    {0,0,0}, {0x18,0x124,0x1fc}, {0x30,0x6c,0x1fc}, {0x48,0x1dc,0x1f4},
    {0x5c,0x264,0x204}, {0x70,0x300,0x20c}, {0x78,0x39c,0x28}
};
static inline uint32_t sdk5_call_word(const struct sdk5_layout *p,unsigned i,bool patched)
{
    const struct sdk5_call *c=sdk5_calls+i;
    uint32_t target=c->target+(p->descriptor_r4 && i>=4 ? 8 : 0);
    uint32_t delta=p->read+(patched?c->entry:target)-(p->dispatch+c->site)-8;
    return 0xeb000000u|((delta>>2)&0xffffff);
}

// The SDK5 startup loads two 16-byte records from ARM7i. Check the
// actual destinations, initialized lengths and zero ranges before the
// first save write. The loader advances the destination before zeroing.
static inline bool sdk5_relocation_space(const uint8_t *arm, const struct xulu_twl_segment *extra,
                                         const uint8_t *data, uint32_t limit)
{
    uint32_t begin=xulu_twl_word(arm+0x5bc), end=xulu_twl_word(arm+0x5c0);
    uint32_t src=xulu_twl_word(arm+0x5c4);
    if (begin<extra->target || end<begin || end-begin!=32 ||
        end-extra->target>extra->length || src<extra->target || src>begin) return false;
    const uint8_t *p=data+(begin-extra->target);
    for (unsigned i=0;i<2;++i,p+=16) {
        uint32_t dest=xulu_twl_word(p), n=xulu_twl_word(p+4), zero=xulu_twl_word(p+12);
        const uint32_t low=i?0x02f88000:0x03000000, high=i?limit:0x03040000;
        if (dest<low || dest>=high || !n || n>begin-src ||
            n>high-dest || zero>high-dest-n) return false;
        src+=n;
    }
    return src==begin;
}

// Distinguish a tiled 4 KiB page (including a partial last page)
// from an ordinary relocation failure. This is diagnostic evidence only.
static inline bool sdk5_repeated_pages(const uint8_t *data,uint32_t length)
{
    return length>=8192 && !memcmp(data,data+4096,length-4096);
}

static inline bool sdk5_startup_safe(const uint8_t *arm, uint32_t length,
                                     const struct xulu_twl_segment *extra, const uint8_t *data)
{
    const struct sdk5_layout *layout=sdk5_layout_for(arm,length);
    if (!layout && !sdk5_compact_startup(arm,length)) return true;
    return sdk5_relocation_space(arm+(layout?layout->startup_shift:0),extra,data,0x02ffc000);
}
