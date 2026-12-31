#include "../arm9/source/cart/fat-mirror.h"
#include <assert.h>
#include <stdio.h>
static uint8_t disk[2100][512];
static unsigned reads,writes,fail_read,fail_write;
static bool rd(uint32_t at,uint32_t n,void *out){
    if (++reads==fail_read) return false;
    assert(n==1 && at<2100);
    memcpy(out,disk[at],512);
    return true;
}
static bool wr(uint32_t at,uint32_t n,const void *in){
    if (++writes==fail_write) return false;
    assert(at+n<=2100);
    memcpy(disk[at],in,512*n);
    return true;
}
int main(void){
    struct nrio_fat_pair p;
    uint8_t *b=disk[0];
    b[12]=2;b[13]=128;b[14]=12;b[16]=2;b[18]=8;b[22]=122;
    b[34]=60;b[510]=85;b[511]=170;
    nrio_pair_detect(&p,b,3991808);
    assert(p.start==12 && p.length==122);
    uint8_t src[1024]={0};
    src[6]=7;
    disk[12][4]=88;
    src[4]=88;
    src[512+10]=9;
    assert(nrio_pair_write(&p,12,2,src,rd,wr));
    assert(writes==4 && disk[134][6]==7 && disk[134][4]==0 && disk[135][10]==9);
    src[6]=0;
    assert(nrio_pair_write(&p,12,1,src,rd,wr) && !disk[134][6]);
    disk[134][6]=5;src[6]=8;
    assert(!nrio_pair_write(&p,12,1,src,rd,wr) && writes==6);
    disk[134][6]=0;fail_read=reads+2;
    assert(!nrio_pair_write(&p,12,1,src,rd,wr) && writes==6);
    fail_write=writes+2;
    assert(!nrio_pair_write(&p,12,1,src,rd,wr) && !disk[134][6]);
    assert(!nrio_pair_write(&p,UINT32_MAX,2,src,rd,wr));
    b[16]=1;nrio_pair_detect(&p,b,3991808);assert(!p.length);
    b[16]=2;b[22]=0;nrio_pair_detect(&p,b,3991808);assert(!p.length);
    memset(disk,0,sizeof disk);
    b[12]=2;b[13]=32;b[14]=32;b[16]=2;b[34]=61;b[36]=0xe0;b[37]=3;
    b[44]=2;b[510]=85;b[511]=170;
    nrio_pair_detect(&p,b,0x400000);
    assert(p.wide && p.start==32 && p.length==992 && p.data==2016);
    memset(src,0,sizeof src);
    disk[1024][11]=0xa0;
    src[8]=1;src[10]=1;src[11]=0xb0;
    assert(nrio_pair_write(&p,32,1,src,rd,wr));
    assert(disk[1024][11]==0xa0 && disk[1024][8]==1 && disk[1024][10]==1);
    disk[1024][10]=2;
    src[8]=2;
    assert(!nrio_pair_write(&p,32,1,src,rd,wr));
    assert(disk[32][8]==1);
    b[40]=0x81;nrio_pair_detect(&p,b,0x400000);assert(!p.length);
    puts("PASS FAT32 mirrored links, reserved bits, conflicts and active FAT");
    puts("PASS FAT16 mirrored changes, unrelated discrepancies, frees, conflicts and IO errors");
}
