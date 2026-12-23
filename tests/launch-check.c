#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "cart/launch-check.h"

struct fake {
    bool partition, fat32, fail, cycle, cancel, bad_chain, reject_visit;
    unsigned visited;
    uint32_t visited_lba[2];
};
static void put(uint8_t *p, uint32_t v, unsigned n) {
    for(unsigned i=0;i<n;i++) p[i]=v>>(i*8);
}
static bool read(void *context, uint32_t sector, uint8_t b[512]) {
    struct fake *f=context;
    memset(b, 0, 512);
    b[510]=0x55; b[511]=0xaa;
    unsigned start=f->partition ? 63 : 0;
    if (f->partition && !sector) {
        b[446+4]=f->fat32 ? 0xc : 6;
        put(b+446+8,start,4); put(b+446+12,0x300000,4);
        return true;
    }
    if (sector==start) {
        b[0]=0xeb; put(b+11,512,2); b[13]=32;
        put(b+14,1,2); b[16]=2;
        put(b+17,f->fat32 ? 0 : 512,2);
        put(b+22,f->fat32 ? 0 : 64,2);
        put(b+32,f->fat32 ? 0x280000 : 0x100000,4);
        put(b+36,f->fat32 ? 1024 : 0,4);
        if (!f->fat32) put(b+22,256,2);
        if (f->fat32) b[40]=0x81; /* FAT 2 active. */
        return true;
    }
    assert(sector==start+1+(f->fat32 ? 1024 : 0));
    if (f->fail) return false;
    unsigned width=f->fat32 ? 4 : 2;
    put(b+width*2, f->bad_chain ? 0 : 7, width);
    put(b+width*7, f->cycle ? 2 : 0x0ffffff8, width);
    return true;
}
static bool proceed(void *context) { return !((struct fake *)context)->cancel; }
static bool visit(void *context, uint32_t lba, uint32_t sectors) {
    struct fake *f=context;
    assert(sectors==32 && f->visited<2);
    f->visited_lba[f->visited++]=lba;
    return !f->reject_visit;
}
struct fat12_fixture {
    uint8_t boot[512], fat[6 * 512];
    unsigned reserved, fat_sectors, total_sectors;
    bool partition, fail_boundary;
};

static bool read_fat12(void *context, uint32_t sector, uint8_t b[512]) {
    struct fat12_fixture *f = context;
    const uint32_t base = f->partition ? 32 : 0;
    if (!sector && base) {
        memset(b, 0, 512);
        b[510] = 0x55; b[511] = 0xaa;
        b[446+4] = 1;
        put(b+446+8, base, 4);
        put(b+446+12, f->total_sectors, 4);
        return true;
    }
    if (sector == base) {
        memcpy(b, f->boot, 512);
        return true;
    }
    const uint32_t fat_start = base + f->reserved;
    assert(sector >= fat_start && sector - fat_start < f->fat_sectors);
    const uint32_t index = sector - fat_start;
    if (f->fail_boundary && index == 1) return false;
    assert(index < sizeof(f->fat) / 512);
    memcpy(b, f->fat + index * 512, 512);
    return true;
}

static void put_fat12(struct fat12_fixture *f, unsigned cluster, unsigned value) {
    unsigned shift = (cluster & 1) * 4;
    uint8_t *p = f->fat + cluster + cluster / 2;
    unsigned pair = p[0] | (p[1] << 8);
    put(p, (pair & ~(0xfff << shift)) | (value << shift), 2);
}

static void check_fat12(const char *boot_sector) {
    struct fat12_fixture f = {0};
    struct nrio_launch_chain chain;
    // BPB fields from the NSMB capture, with synthetic FAT data.
    f.boot[0] = 0xeb; f.boot[13] = 128; f.boot[16] = 2;
    f.boot[510] = 0x55; f.boot[511] = 0xaa;
    put(f.boot + 11, 512, 2);
    put(f.boot + 14, 116, 2);
    put(f.boot + 17, 2048, 2);
    put(f.boot + 22, 6, 2);
    put(f.boot + 32, 234112, 4);
    if (boot_sector) {
        FILE *fp = fopen(boot_sector, "rb");
        assert(fp && fread(f.boot, 1, 512, fp) == 512 && fgetc(fp) == EOF);
        fclose(fp);
    }
    f.reserved = f.boot[14] | (f.boot[15] << 8);
    f.fat_sectors = f.boot[22] | (f.boot[23] << 8);
    f.total_sectors = (uint32_t)f.boot[32] | ((uint32_t)f.boot[33] << 8) |
                      ((uint32_t)f.boot[34] << 16) | ((uint32_t)f.boot[35] << 24);
    const unsigned root_entries = f.boot[17] | (f.boot[18] << 8);
    const unsigned data_start = f.reserved + f.boot[16] * f.fat_sectors + (root_entries + 15) / 16;
    // Odd entry 341 straddles sectors; 342 is even on the next sector.
    put_fat12(&f, 340, 0xff7);
    put_fat12(&f, 341, 342);
    put_fat12(&f, 342, 7);
    put_fat12(&f, 7, 0xfff);
    for (unsigned i = 0; i < 2; ++i) {
        f.partition = i != 0;
        assert(nrio_check_launch_chain(read_fat12,NULL,&f,341,0x20001,&chain)==NRIO_LAUNCH_CHAIN_OK);
        assert(chain.runs == 2 && chain.first_sector == i*32+data_start+339*128 &&
               chain.last_sector == i*32+data_start+5*128);
    }
    f.fail_boundary = true;
    assert(nrio_check_launch_chain(read_fat12,NULL,&f,341,0x20001,&chain)==NRIO_LAUNCH_CHAIN_IO);
    f.fail_boundary = false;
    assert(nrio_check_launch_chain(read_fat12,NULL,&f,340,1,&chain)==NRIO_LAUNCH_CHAIN_INVALID);
    assert(nrio_check_launch_chain(read_fat12,NULL,&f,341,1,&chain)==NRIO_LAUNCH_CHAIN_INVALID);
    f.boot[13] = 16;
    assert(nrio_check_launch_chain(read_fat12,NULL,&f,341,1,&chain)==NRIO_LAUNCH_CHAIN_LAYOUT);
}

static unsigned mode, visits;
static bool sector(void *context, uint32_t at, uint8_t *b)
{
    (void)context;
    memset(b, 0, 512);
    if (!at) {
        b[0]=0xeb;
        memcpy(b+3,"DSGBAFLS",8);
        if (mode==1) b[3]='X';
        b[12]=2; b[13]=128; b[14]=14; b[16]=2; b[18]=8;
        b[22]=121; b[32]=0xc0; b[33]=0xb6; b[34]=0x3c;
        if (mode==5) b[22]=120;
        memcpy(b+54,"FAT16   ",8);
        if (mode==6) { b[32]+=32; memset(b+54,0,8); }
        if (mode==7) b[16]=1;
        if (mode==8) { b[13]=64; put(b+32,384+31000*64,4); }
        b[510]=0x55; b[511]=0xaa;
        return true;
    }
    assert(at==14 || at==135 || at==134 || at==255);
    if (mode==2 && at==135) return false;
    unsigned next=mode==3 ? 30976 : 30975;
    if (mode==4 && at==135) next=12;
    b[4]=next; b[5]=next>>8;
    b[510]=b[511]=0xff;
    return true;
}
static bool legacy_visit(void *context, uint32_t first, uint32_t n)
{
    (void)context;
    assert(n==(mode==8?64:128) && (first==384 || first==384+(30975-2)*n));
    ++visits;
    return true;
}
static void legacy(void)
{
    struct nrio_launch_chain chain;
    const int expected[]={NRIO_LAUNCH_CHAIN_OK,NRIO_LAUNCH_CHAIN_OK,NRIO_LAUNCH_CHAIN_IO,
                          NRIO_LAUNCH_CHAIN_INVALID,NRIO_LAUNCH_CHAIN_INVALID,NRIO_LAUNCH_CHAIN_LAYOUT};
    for (mode=0;mode<6;++mode) {
        visits=0;
        int rc=nrio_walk_launch_chain(sector,NULL,legacy_visit,NULL,2,131072,&chain);
        assert(rc==expected[mode]);
        assert(visits==(mode<2 ? 2 : (mode==5 ? 0 : 1)));
    }
    visits=0;
    mode=6;
    assert(nrio_walk_launch_chain(sector,NULL,legacy_visit,NULL,2,131072,&chain)==NRIO_LAUNCH_CHAIN_OK);
    mode=7;
    assert(nrio_check_launch_chain(sector,NULL,NULL,2,1,&chain)==NRIO_LAUNCH_CHAIN_LAYOUT);
    mode=8;
    assert(nrio_walk_launch_chain(sector,NULL,legacy_visit,NULL,2,65536,&chain)==NRIO_LAUNCH_CHAIN_OK);
    mode=visits=0;
    assert(nrio_walk_launch_chain(sector,NULL,legacy_visit,NULL,30976,1,&chain)==NRIO_LAUNCH_CHAIN_INVALID);
    assert(!visits);
    puts("PASS bounded legacy FAT16, mirror failure and disagreement, out-of-table links");
}

int main(int argc, char **argv) {
    legacy();
    struct fake f={0};
    struct nrio_launch_chain chain;
    for (int i=0; i<3; i++) {
        f.partition=i!=0; f.fat32=i==2;
        assert(nrio_check_launch_chain(read,proceed,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_OK);
        assert(chain.runs==2 && chain.last_sector-chain.first_sector==5*32);
        f.visited=0;
        assert(nrio_walk_launch_chain(read,proceed,visit,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_OK);
        assert(f.visited==2 && f.visited_lba[0]==chain.first_sector &&
               f.visited_lba[1]==chain.last_sector);
    }
    f.reject_visit=true; f.visited=0;
    assert(nrio_walk_launch_chain(read,proceed,visit,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_INVALID);
    assert(f.visited==1);
    f.cycle=true;
    assert(nrio_check_launch_chain(read,proceed,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_INVALID);
    f.cycle=false; f.bad_chain=true;
    assert(nrio_check_launch_chain(read,proceed,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_INVALID);
    f.bad_chain=false; f.fail=true;
    assert(nrio_check_launch_chain(read,proceed,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_IO);
    f.fail=false; f.cancel=true;
    assert(nrio_check_launch_chain(read,proceed,&f,2,0x4001,&chain)==NRIO_LAUNCH_CHAIN_CANCELLED);
    check_fat12(argc > 1 ? argv[1] : NULL);
    puts("FAT12/16/32 ROM-chain checks passed");
}
