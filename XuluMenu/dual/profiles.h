#pragma once
struct dual_profile { unsigned id, header, code, hook, call; };
static inline const struct dual_profile *dual_lookup(unsigned id)
{
    static const struct dual_profile known[]={
        {0x4f455249, 0x71b3e329, 0x547abc14, 0x206f8b4, 0xeb0228d5}, // IREO
        {0x46445249, 0x93ab2f86, 0x4beef2c3, 0x206f8f0, 0xeb0228e4}, // IRDF
        {0x46455249, 0x99b9a1c2, 0xa471d130, 0x206f8c4, 0xeb0228d9}, // IREF
        {0x49445249, 0xb32a0839, 0x64fed785, 0x206f860, 0xeb0228c0}, // IRDI
        {0x49455249, 0x860d5360, 0x9055ae7e, 0x206f834, 0xeb0228b5}, // IREI
        {0x4f445249, 0xfed50896, 0xf81e9918, 0x206f8e0, 0xeb0228e0}, // IRDO
    };
    for(unsigned i=0;i<sizeof known/sizeof known[0];i++)
        if(known[i].id==id) return known+i;
    return 0;
}

// Revisions sharing the exact same aligned command site, startup call,
// and ARM7 layout. Match each header/code pair together.
static inline int dual_revision(const struct dual_profile *p,unsigned h,unsigned code) {
    if(p->header==h && p->code==code)return 1;
    static const struct { unsigned id,header,code; } revisions[]={
#include "revisions.inc"
    };
    for(unsigned i=0;i<sizeof revisions/sizeof revisions[0];i++)
        if(revisions[i].id==p->id && revisions[i].header==h &&
           revisions[i].code==code) return 1;
    return 0;
}
