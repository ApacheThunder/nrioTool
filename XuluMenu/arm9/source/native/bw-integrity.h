#pragma once
#include "bw-profile.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

// Native White save integrity checks. Black 2 and White 2 use different layouts.
// Layout derived from IRAI captures, cross-checked with Project Pokemon BW Save Structure.
enum { BW_COPY=0x24000, BW_TABLE=0x23f00, BW_SIZE=0x80000 };
static uint16_t bw16(const uint8_t *p) { return p[0] | p[1]<<8; }
static inline uint32_t bw_count(const uint8_t *p) {
    p+=BW_TABLE+140;
    return bw16(p) | ((uint32_t)bw16(p+2)<<16);
}
static uint16_t bw_crc(const uint8_t *p,unsigned n) {
    uint16_t crc=0xffff;
    while(n--) {
        crc^=(uint16_t)*p++ << 8;
        for(unsigned i=0;i<8;i++) crc=(crc<<1)^((crc&0x8000)?0x1021:0);
    }
    return crc;
}
static bool bw_complete(const uint8_t *p,size_t n) {
    static const uint16_t other[]={
        0x9c0,0x534,0x68,0x9c,0x1338,0x7c4,0xd54,0x2c,0x658,0xa94,
        0x1ac,0x3ec,0x5c,0x1e0,0xa8,0x460,0x1400,0x2a4,0x2dc,0x34c,
        0x3ec,0xf8,0x2fc,0x94,0x35c,0x1cc,0x168,0xec,0x1b0,0x1c,
        0x4d4,0x34,0x3c,0x1ac,0xb90,0x9c,0x850,0x28,0x284,0x10,
        0x5c,0x16c,0x40,0xfc
    };
    if(!p || n!=BW_SIZE || memcmp(p,p+BW_COPY,BW_COPY))return false;
    const uint8_t *t=p+BW_TABLE;
    if(memcmp(t+144,"\x9c\x3f\x02\x00\x27\x35\x05\x31\x00\x00",10) ||
       bw_crc(t,140)!=bw16(t+154))return false;
    unsigned start=0;
    for(unsigned i=0;i<69;i++){
        unsigned len=i==0?0x3e0:i<=24?0xff0:other[i-25];
        if(start+len+4>BW_TABLE)return false;
        unsigned sum=bw16(t+2*i);
        if(sum!=bw16(p+start+len+2) || sum!=bw_crc(p+start,len))return false;
        start=(start+len+4+255)&~255u;
    }
    return start==BW_TABLE;
}
// Player block fields checked against PKHeX PlayerData5 and IRAI captures.
// 0 = malformed, 1 = pre-trainer setup, 2 = named trainer.
enum { BW_PLAYER=0x19400 };
static unsigned bw_profile(const uint8_t *image) {
    const uint8_t *p=image+BW_PLAYER;
    if((p[31]!=20 && p[31]!=21) || p[33]>1)return 0;
    unsigned i=4;
    while(i<24 && !p[i])i++;
    if(i==24)return bw_count(image)==1 ? 1 : 0;
    for(i=4;i<20;i+=2){
        unsigned ch=bw16(p+i);
        if(ch==0xffff || !ch)return i>4 ? 2 : 0;
    }
    return 0;
}

static inline bool bw_named_save(const uint8_t *save, const uint8_t *code)
{
    const struct bw_profile_info *title=bw_title(code);
    return title && bw_complete(save,BW_SIZE) && bw_profile(save)==2 &&
           save[BW_PLAYER+31]==title->edition && save[BW_PLAYER+30]==title->language;
}

// Both images must be verified, named profiles before this comparison.
static inline bool irai_same_trainer(const uint8_t *a, const uint8_t *b)
{
    return !memcmp(a+BW_PLAYER+4,b+BW_PLAYER+4,20) &&
           a[BW_PLAYER+33]==b[BW_PLAYER+33];
}

static inline bool bw_newer(const uint8_t *old, const uint8_t *next, const uint8_t *code)
{
    return bw_named_save(old,code) && bw_named_save(next,code) &&
           irai_same_trainer(old,next) && bw_count(next)>bw_count(old) &&
           bw_count(next)!=UINT32_MAX &&
           !memcmp(old+2*BW_COPY,next+2*BW_COPY,BW_SIZE-2*BW_COPY);
}

// A manual restore archives the old save before replacing it. Bind the
// one-use rollback exception to that archive and the exact selected file.
struct irai_restore_note {
    uint32_t magic, selected;
    char archive[144];
};
static inline uint32_t irai_image_tag(const uint8_t *p)
{
    uint32_t h=2166136261u;
    for (unsigned i=0;i<BW_SIZE;i++) h=(h^p[i])*16777619u;
    return h;
}
static inline bool irai_note_valid(const struct irai_restore_note *note, const uint8_t *code, bool shared)
{
    const char prefix[]="fat:/DSYSTEM/BACKUPS/";
    const char *rev=note->archive+sizeof(prefix)+3;
    if (rev[0]!='-' || rev[1]<'0' || rev[1]>'9') return false;
    unsigned value=0,n=1;
    while (n<=3 && rev[n]>='0' && rev[n]<='9') {
        value=value*10+(rev[n]-'0');
        ++n;
    }
    return value<=255 && (n==2 || rev[1]!='0') &&
           note->magic==0x31524958 && !note->archive[143] &&
           !strncmp(note->archive,prefix,sizeof(prefix)-1) &&
           !memcmp(note->archive+sizeof(prefix)-1,code,4) &&
           (shared ? !memcmp(rev+n,"-DS-",4) : !memcmp(rev+n,"-DSI-",5)) &&
           !strstr(note->archive,"..") && !strchr(note->archive+4,':') &&
           !strchr(note->archive,'\\');
}
