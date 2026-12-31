// Exercise libfat page writes against a simulated mounted volume.
#include "../arm9/source/cart/menu-fat.h"
#include <assert.h>
#include <stdio.h>

static uint8_t disk[48][512];
static unsigned writes, order[64], fail, corrupt;
static const struct nrio_fat_pair pair={4,8,22,false,false};
static struct nrio_menu_fat cache;

static bool rd(uint32_t at,uint32_t n,void *data)
{
    assert(n && at+n<=48);
    memcpy(data,disk[at],n*512);
    return true;
}
static bool wr(uint32_t at,uint32_t n,const void *data)
{
    assert(n && at+n<=48 && writes<64);
    order[writes++]=at;
    if (fail==writes) return false;
    memcpy(disk[at],data,n*512);
    if (writes==corrupt) disk[at][100]^=1;
    return true;
}
static void start(void)
{
    memset(disk,0,sizeof disk);
    writes=fail=corrupt=0;
    cache=(struct nrio_menu_fat){.active=true};
}
int main(void)
{
    uint8_t page[8][512]={0}, readback[8][512];
    start();
    for (int i=1;i<=24;i++) {
        page[4][8]=i;
        assert(nrio_menu_write(&cache,&pair,0,8,page,rd,wr));
        assert(nrio_menu_read(&cache,0,8,readback,rd));
        assert(!memcmp(page,readback,sizeof page) && writes==0);
    }
    // Writes to new data clusters may proceed while links are staged.
    assert(nrio_menu_write(&cache,&pair,24,1,page[4],rd,wr));
    assert(writes==1 && !disk[4][8] && !disk[12][8]);
    assert(nrio_menu_write(&cache,&pair,20,1,page[4],rd,wr));
    assert(writes==4 && order[1]==4 && order[2]==12 && order[3]==20);
    assert(!memcmp(disk[4],disk[12],512) && disk[4][8]==24);
    assert(nrio_menu_flush(&cache,&pair,rd,wr) && writes==4);
    // An unchanged neighbouring sector must not cause a whole block swap.
    assert(nrio_menu_write(&cache,&pair,0,8,page,rd,wr) && !cache.dirty);
    start();
    assert(nrio_menu_write(&cache,&pair,4,1,page[4],rd,wr));
    assert(nrio_menu_write(&cache,&pair,5,1,page[4],rd,wr));
    assert(writes==2 && cache.sector==5 && cache.dirty);
    assert(nrio_menu_flush(&cache,&pair,rd,wr) && writes==4);
    for (unsigned i=1;i<=4;i++) {
        start();
        if (i<=2) fail=i; else corrupt=i-2;
        assert(nrio_menu_write(&cache,&pair,4,1,page[4],rd,wr));
        assert(!nrio_menu_write(&cache,&pair,20,1,page[4],rd,wr));
        assert(cache.failed && !disk[20][8] && !nrio_menu_flush(&cache,&pair,rd,wr));
    }
    start();
    struct nrio_fat_pair fat12={4,8,22,true,false};
    page[4][511]=0xaf; page[5][0]=0x5a;
    assert(nrio_menu_write(&cache,&fat12,4,2,page[4],rd,wr));
    assert(nrio_menu_flush(&cache,&fat12,rd,wr));
    assert(!memcmp(disk[4],disk[12],1024) && disk[12][511]==0xaf && disk[13][0]==0x5a);
    disk[13][1]=2;
    page[5][0]=1;
    assert(nrio_menu_write(&cache,&fat12,5,1,page[5],rd,wr));
    assert(!nrio_menu_flush(&cache,&fat12,rd,wr) && disk[13][1]==2);
    puts("PASS coalescing, metadata ordering, readback, both write failures, packed FAT12 and conflicts");
}
