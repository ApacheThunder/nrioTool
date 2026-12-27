#include <assert.h>
#include <stdio.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include "file-browser/file-transfer.h"
#include "cart/launch-check.h"
#define NRIO_CART_DLDI_H
typedef struct { bool (*readSectors)(uint32_t,uint32_t,void *); } DISC_INTERFACE;
static uint32_t bytes=12*16384;
static unsigned spc=64;
static bool sectors(uint32_t lba,uint32_t n,void *data) {
    assert(n==1);
    unsigned char *b=data;
    memset(b,0,512);
    if(bytes>0x10000000){
        unsigned last=(bytes-1)/(spc*512)+2;
        if(!lba){
            b[0]=0xeb;b[12]=2;b[13]=spc;b[14]=1;b[16]=1;b[18]=2;b[22]=128;
            b[34]=24;b[510]=0x55;b[511]=0xaa;
        }else{
            assert(lba<=128);
            for(unsigned i=0;i<256;i++){
                unsigned c=(lba-1)*256+i;
                unsigned v=c==last?0xffff:c+1;
                b[2*i]=v;b[2*i+1]=v>>8;
            }
        }
        return true;
    }
    if (!lba) {
        b[0]=0xeb; b[12]=2; b[13]=128; b[14]=1; b[16]=1;
        b[17]=0xd0; b[18]=7; b[19]=0x80; b[20]=0x32; b[22]=2;
        b[510]=0x55; b[511]=0xaa;
    } else {
        assert(lba==1);
        b[3]=5;b[7]=0x70;b[10]=0xf0;b[11]=0xff;
    }
    return true;
}
static const DISC_INTERFACE *nrioTool_mounted_cart_sectors(void) {
    static DISC_INTERFACE disk={sectors};
    return &disk;
}
static int fake_stat(const char *p,struct stat *st) {
    (void)p; st->st_ino=2; st->st_size=bytes;st->st_mtime=77;return 0;
}
#define stat(p,s) fake_stat(p,s)
unsigned nrio_indexed_chunks;
#include "file-browser/copy-index.inc"
int main(void) {
    assert(!mkdir("cart:",0700) && !mkdir("cart:/DSYSTEM",0700));
    struct copy_index idx={0};
    index_begin(&idx,"temp",12*16384);
    assert(idx.cache && idx.count==12 && idx.lba[4]==512 && idx.lba[8]==768);
    idx.cache->key.header=42;
    for(unsigned i=0;i<12;i+=2){
        index_watch(&idx,i,2);
        for(unsigned j=0;j<64;j++){
            unsigned a=i+j/32,k=j%32;
            if(a==3 && k==2) continue;
            copy_observe(&nrio_observer,idx.lba[a]+k,0x200000+a*16384+k*512+
                         ((a==5 && k>=24)?0x40000:0),a==2 && k==3);
        }
        for(unsigned j=0;j<2;j++)idx.cache->tag[i+j]=copy_tag(&nrio_observer.block[j]);
    }
    nrio_observer.count=0;
    index_finish(&idx,"dest");
    assert(nrio_indexed_chunks==9);
    FILE *f=fopen("cart:/DSYSTEM/0000002A.B74","rb");
    assert(f && fread(idx.cache,1,sizeof(*idx.cache)+48,f)==sizeof(*idx.cache)+48 && !fclose(f));
    assert(!b7_miss(idx.cache,&idx.cache->key));
    for(unsigned i=0;i<12;i++)
        assert(idx.cache->tag[i]==((i==2||i==3||i==5)?1:b7_tag(0x200000+i*16384)));
    index_reset(&idx);
    for(spc=64;spc<=128;spc*=2){
        bytes=B7_MAX_BYTES;
        index_begin(&idx,"temp",bytes);
        assert(idx.cache && idx.count==32768 && idx.lba[32767]==161+32767*32);
        idx.cache->key.header=spc;
        index_watch(&idx,32767,2);assert(!nrio_observer.count);
        index_watch(&idx,0,3);assert(!nrio_observer.count);
        for(unsigned i=0;i<idx.count;i+=2){
            index_watch(&idx,i,2);
            for(unsigned j=0;j<64;j++){
                unsigned a=i+j/32;
                copy_observe(&nrio_observer,idx.lba[a]+j%32,0x1000000+(i*32+j)*512,a==16384);
            }
            for(unsigned k=0;k<2;k++)idx.cache->tag[i+k]=copy_tag(&nrio_observer.block[k]);
        }
        nrio_observer.count=0;
        unsigned before=nrio_indexed_chunks;
        index_finish(&idx,"dest");
        assert(nrio_indexed_chunks==before+32767);
        char name[80];
        snprintf(name,sizeof name,"cart:/DSYSTEM/%08X.B74",spc);
        f=fopen(name,"rb");
        assert(f && fread(idx.cache,1,131120,f)==131120 && fgetc(f)==EOF && !fclose(f));
        assert(!b7_miss(idx.cache,&idx.cache->key) && idx.cache->tag[16384]==1);
        idx.cache->tag[32767]=1;
        index_finish(&idx,"dest");
        assert(nrio_indexed_chunks==before+32767);
        bytes=0x10000001;
        index_begin(&idx,"temp",bytes);
        assert(idx.count==16385 && idx.cache && idx.cache->tag[16384]==1);
        index_reset(&idx);
        index_begin(&idx,"temp",0x20000001);
        assert(!idx.cache);
    }
    puts("PASS 512 MiB index, 32/64 KiB FAT clusters, upper ECC and trimmed tail");
    puts("PASS indexed 9/12, excluded ECC, incomplete and split chunks");
}
