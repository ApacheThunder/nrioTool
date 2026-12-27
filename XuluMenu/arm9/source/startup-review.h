#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../common/twl-native-boot.h"

// Only match the observed startup bytes. A title, file size or missing
// marker by itself cannot establish that a particular copy will fail.
static inline bool xulu_startup_review(const char *path, const uint8_t *code)
{
    uint32_t known;
    if (!memcmp(code,"VPFV",4)) known=0xd76ff64bu;
    else if (!memcmp(code,"V2GV",4)) known=0x9c68e863u;
    else if (!memcmp(code,"VC2E",4)) known=0xc534c0f6u;
    else if (!memcmp(code,"VC2V",4)) known=0x5f50ef96u;
    else return false;

    FILE *f=fopen(path,"rb");
    if (!f) return false;
    uint8_t header[0x30], block[256];
    bool match=fread(header,1,sizeof header,f)==sizeof header &&
        !memcmp(header+12,code,4) && header[18]==2 && header[30]==0 &&
        xulu_twl_word(header+32)==0x4000 && xulu_twl_word(header+36)==0x02004800 &&
        xulu_twl_word(header+40)==0x02004000 && !fseek(f,0x4000,SEEK_SET);
    uint32_t hash=2166136261u;
    for (unsigned i=0; match && i<8; ++i) {
        match=fread(block,1,sizeof block,f)==sizeof block;
        if (match) for (unsigned j=0;j<sizeof block;++j) hash=(hash^block[j])*16777619u;
    }
    return fclose(f)==0 && match && hash==known;
}
