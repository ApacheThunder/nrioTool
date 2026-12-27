#pragma once
#include <stdint.h>
#include <string.h>

// The virtual cartridge advertises its active profile via the normal B8
// response. Neither a title ID alone nor a .4MB marker enables saving.
static inline uint32_t xulu_nand_id(const uint8_t *h)
{
    const unsigned block=h[0x96]+256u*h[0x97];
    if(!block)return 0;
    if(h[18]==3 && h[20]==10 && block==0x74 && !memcmp(h+12,"USKV",4))
        return 0x48007fc2;
    if(h[18]!=0)return 0;
    if(h[20]==10 && ((block==912 && !memcmp(h+12,"UXBP",4)) ||
       (block==848 && (!memcmp(h+12,"UORP",4) || !memcmp(h+12,"UORE",4)))))
        return 0x08007fc2;
    if(h[20]==8 && block==80 && !memcmp(h+12,"UORJ",4))return 0x08001fc2;
    if(h[20]==9 && block==400 && !memcmp(h+12,"AXBJ",4))return 0x08003fc2;
    return 0;
}
