#pragma once
#include "profiles.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static inline uint32_t dual_word(const uint8_t *p) {
    uint32_t value;
    memcpy(&value,p,4);
    return value;
}

// Translations sometimes change just the 12-byte display title. Check
// the supplied header checksum first, then compare a normalized copy.
// Never normalize game ID, revision, layout or either executable.
static inline unsigned dual_header_crc16(const uint8_t *h) {
    unsigned crc=0xffff;
    for(unsigned i=0;i<0x15e;i++){
        crc^=h[i];
        for(unsigned j=0;j<8;j++)crc=(crc>>1)^((crc&1)?0xa001:0);
    }
    return crc;
}

static inline int dual_build(const struct dual_profile *p,uint8_t *h,uint32_t code) {
    if(dual_revision(p,crc32(0,h,512),code))return 1;
    if(dual_header_crc16(h)!=(dual_word(h+0x15c)>>16))return 0;
    const char *title=h[14]=='E'?"POKEMON B2\0":"POKEMON W2\0";
    memcpy(h,title,12);
    unsigned crc=dual_header_crc16(h);
    h[0x15e]=crc;
    h[0x15f]=crc>>8;
    return dual_revision(p,crc32(0,h,512),code);
}

// Use the same bounded workspace in the 4 MiB cart menu and DSi launcher.
// Validate before save preparation or publishing either table.
static inline const char *dual_validate(const char *path,uint32_t size,
                                        const uint8_t *prior) {
    uint8_t h[512];
    const char *error="Could not read game header.";
    FILE *f=fopen(path,"rb");
    if(!f)return error;
    uint8_t *buf=NULL;
    if(fread(h,1,sizeof h,f)!=sizeof h || (prior && memcmp(h,prior,512)))goto done;
    const struct dual_profile *p=dual_lookup(dual_word(h+12));
    error="Unsupported large ROM version.";
    if(!p || h[18]!=2 || h[20]!=12 || h[30] || size<=0x10000000 || size>0x20000000 ||
       dual_word(h+32)!=0x4000 || dual_word(h+36)!=0x02004800 ||
       dual_word(h+40)!=0x02004000 || dual_word(h+44)>=0x80000 ||
       dual_word(h+52)!=0x02380000 || dual_word(h+56)!=0x02380000 ||
       dual_word(h+60)!=0x28f84)goto done;
    error="ROM trimmed into game data.";
    if(dual_word(h+128)<0x8000 || dual_word(h+128)>size)goto done;
    error="Not enough RAM to check ROM.";
    buf=malloc(0x4000);
    if(!buf)goto done;
    for(unsigned cpu=0;cpu<2;cpu++){
        unsigned off=32+16*cpu;
        uint32_t left=dual_word(h+off+12),pos=dual_word(h+off),sum=0;
        error="Could not read game code.";
        if(pos>size || left>size-pos || fseek(f,pos,SEEK_SET))goto done;
        while(left){
            unsigned n=left>0x4000?0x4000:left;
            if(fread(buf,1,n,f)!=n)goto done;
            sum=crc32(sum,buf,n);
            left-=n;
        }
        if(!cpu){
            error="Unsupported ARM9 revision.";
            if(!dual_build(p,h,sum))goto done;
        }else{
            error="Unsupported ARM7 revision.";
            if(sum!=0x6960d3cb)goto done;
        }
    }
    // Redirect two high entries only when the last three chunks are
    // identical, or when all three are supplied by verified FF padding.
    if(size>0x1fff4000){
        error="Need three equal tail chunks.";
        if(size!=0x20000000 || fseek(f,0x1fff4000,SEEK_SET) ||
           fread(buf,1,0x4000,f)!=0x4000)goto done;
        for(unsigned i=0;i<0x8000;i+=512)
            if(fread(h,1,512,f)!=512 || memcmp(h,buf+(i%0x4000),512))goto done;
    }
    error=NULL;
done:
    free(buf);
    if(fclose(f))return "Could not close game file.";
    return error;
}
