#pragma once
#include <stdint.h>
#include <stdbool.h>

// WRAM-relative offsets. A release byte in the SDK version word may
// differ even when the complete startup, heap and save code is identical.
struct sdk5_layout {
    uint32_t length, normalized, read, heap, dispatch, wram;
};

static inline const struct sdk5_layout *sdk5_layout_for(const uint8_t *arm,uint32_t length)
{
    static const struct sdk5_layout layouts[]={
        {0x28f84,0xcf1479a4,0xee40,0x5e88,0xf4dc,0x11414},
        {0x2909c,0x52b1f379,0xeea4,0x5ee4,0xf540,0x1152c},
        {0x2909c,0x34d7b1f7,0xeea4,0x5ee4,0xf540,0x1152c},
        {0x2914c,0xa5f76744,0xeef4,0x5ee4,0xf5d0,0x115dc},
        {0x29164,0x7a56e5db,0xeef4,0x5ee4,0xf5d0,0x115dc},
    };
    uint32_t hash=2166136261u;
    bool computed=false;
    for (unsigned i=0;i<sizeof layouts/sizeof layouts[0];i++) {
        const struct sdk5_layout *p=layouts+i;
        if (length!=p->length) continue;
        if (!computed) {
            for (unsigned k=0;k<length;k++)
                hash=(hash^(k==0x5ec?0:arm[k]))*16777619u;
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
    uint32_t delta=p->read+(patched?c->entry:c->target)-(p->dispatch+c->site)-8;
    return 0xeb000000u|((delta>>2)&0xffffff);
}
