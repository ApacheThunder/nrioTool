// ARDS subset. No direct writes to I/O, the loader, SRAM or the card bus.
#include "../common/ar.h"
#include <stdbool.h>

static bool ram(uint32_t a, unsigned n) {
    return a >= 0x02000000 && a <= 0x02380000-n;
}
// After installation the IRQ literal offset is no longer needed.
// In dual-map games the loader replaces it with the command hook address.
static bool writable(const struct ar_list *codes, uint32_t a, unsigned n) {
    if (!ram(a,n)) return false;
    uint32_t hook=codes->site;
    if (hook<0x02000000 || hook>=0x02380000) return true;
    return (a+n<=0x02004940 || a>=0x02004960) &&
           (a+n<=0x02004980 || a>=0x02004984) &&
           (a+n<=0x02004a00 || a>=0x02004d40) &&
           (a+n<=hook || a>=hook+8);
}
static uint32_t load(uint32_t a, unsigned n) {
    if (n==4) return *(volatile uint32_t *)a;
    if (n==2) return *(volatile uint16_t *)a;
    return *(volatile uint8_t *)a;
}
static void store(uint32_t a, unsigned n, uint32_t v) {
    if (n==4) *(volatile uint32_t *)a=v;
    else if (n==2) *(volatile uint16_t *)a=v;
    else *(volatile uint8_t *)a=v;
}

void ar_tick(const struct ar_list *codes) {
    unsigned count=codes->count;
    if (count>AR_LINES) return;
    // Publish the complete helper before the guarded instruction. The
    // destination and length are fixed, never read from a command.
    if (codes==(const struct ar_list *)(AR_BASE+AR_OFFSET) && count==3 &&
        codes->line[AR_HELPER_SLOT-1].op==AR_HELPER_TAG) {
        if (codes->site!=0xf4 || codes->line[AR_HELPER_SLOT-1].value!=76 ||
            codes->line[0].op!=0x520009f8 || codes->line[1].op!=0x020009f8 ||
            codes->line[2].op!=0xd2000000 || codes->line[2].value) return;
        uint32_t current=load(0x020009f8,4);
        if (current!=codes->line[0].value && current!=codes->line[1].value) return;
        volatile uint32_t *dst=(volatile uint32_t *)0x023ff100;
        for (unsigned i=0;i<19;i++) {
            struct ar_line line=codes->line[AR_HELPER_SLOT+i/2];
            dst[i]=(i&1)?line.value:line.op;
        }
    }
    uint32_t offset=0,data=0;
    unsigned skip=0,loop=0,left=0,budget=1024;
    for (unsigned pc=0;pc<count && budget;pc++) {
        --budget;
        uint32_t op=codes->line[pc].op, v=codes->line[pc].value;
        unsigned t=op>>28, d=op>>24, a=op&0xfffffff;
        if (t==14) {
            if (v>512 || (v+7)/8>count-pc-1) return;
            if (!skip) {
                a+=offset;
                if (!writable(codes,a,v) || budget<v) return;
                budget-=v;
                const uint8_t *src=(const uint8_t *)&codes->line[pc+1];
                for (unsigned i=0;i<v;i++) store(a+i,1,src[i]);
            }
            pc+=(v+7)/8;
        } else if (d==0xd2 || d==0xd1) {
            if (left) { --left; pc=loop; skip=0; }
            else if (d==0xd2) offset=data=skip=0;
        } else if (d==0xd0) {
            if (skip) --skip;
        } else if (t>=3 && t<=10) {
            if (skip) { ++skip; continue; }
            unsigned n=t<7?4:2;
            if (!a) a=offset;
            if ((!ram(a,n) && !(n==2 && (a==0x04000100 || a==0x04000130 || a==0x04000136 ||
                 a==0x027fffa8))) || a&(n-1)) return;
            uint32_t x=load(a,n);
            if (n==2) { x&=~(v>>16); v&=65535; }
            unsigned cmp=(t-3)&3;
            if (!(cmp==0?v>x:cmp==1?v<x:cmp==2?v==x:v!=x)) skip=1;
        } else if (skip) continue;
        else if (t<=2) {
            unsigned n=4u>>t;
            a+=offset;
            if (!writable(codes,a,n) || a&(n-1)) return;
            store(a,n,v);
        } else if (t==11) {
            a+=offset;
            if (!ram(a,4) || a&3) return;
            offset=load(a,4);
        } else if (op==0xc0000000) { loop=pc; left=v; }
        else if (d==0xd3) offset=v;
        else if (d==0xd4) data+=v;
        else if (d==0xd5) data=v;
        else if (d==0xdc) offset+=v;
        else if (d>=0xd6 && d<=0xdb) {
            unsigned n=4u>>(d>=0xd9?d-0xd9:d-0xd6);
            a=v+offset;
            if (!ram(a,n) || a&(n-1)) return;
            if (d>=0xd9) data=load(a,n);
            else { if(!writable(codes,a,n))return; store(a,n,data); offset+=n; }
        } else if (t==15) {
            if (v>512 || !writable(codes,a,v) || !ram(offset,v) || budget<v) return;
            budget-=v;
            for (unsigned i=0;i<v;i++) store(a+i,1,load(offset+i,1));
        } else return;
    }
}
