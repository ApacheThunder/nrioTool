// Optional private raw-main capture. All redirected pages are RAM-only.
#include "diagnostics/legacy-nrio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>

static struct legacy_volume volume;
static FILE *dump;
static unsigned mode, calls, match, goal;
static const unsigned moved=0x500000/512, original=0xc41c000/512;

uint32_t nrio_update_crc32(uint32_t init,const uint8_t *buf,size_t n)
{
    return crc32(~init,buf,n)^UINT32_MAX;
}
static bool read_raw(uint32_t lba,uint32_t n,void *out)
{
    unsigned pos=lba;
    if (mode) {
        if (lba==moved) pos=original;
        if (lba>=moved-512 && lba<moved-480) pos=original-moved+lba;
    }
    if (fseek(dump,(long)pos*512,SEEK_SET) || fread(out,512,n,dump)!=n) return false;
    if (mode && lba==moved) {
        uint32_t *map=out;
        map[0]=(moved-512)*512;
        if (mode==2) map[2]=map[1];
        if (mode==3 && n==32 && ++calls==2) map[1]^=1;
        if (mode==4) map[1]=0x80000000;
    }
    return true;
}
static int progress(uint32_t lba,uint32_t capacity,bool found)
{
    assert(capacity==volume.capacity);
    if (lba>goal) return -1;
    if (!found) return 1;
    if (lba!=goal) return 0;
    match++;
    return 1;
}
int main(int argc,char **argv)
{
    assert(argc==2 && (dump=fopen(argv[1],"rb")));
    volume.capacity=0x400000;
    volume.raw=read_raw;
    for (mode=0;mode<=4;mode++) {
        goal=mode?moved:original;
        calls=match=0;
        bool ok=legacy_scan(&volume,progress);
        fprintf(stderr,"mode %u ok %d match %u\n",mode,ok,match);
        assert(ok==(mode<=1) && match==ok);
        if (ok) {
            assert(volume.snapshot && volume.map_pages==1);
            unsigned char data[512];
            assert(legacy_read_sectors(&volume,0,1,data) && !memcmp(data+3,"DSGBAFLS",8));
            assert(!legacy_read_sectors(&volume,4096*32,1,data));
        }
    }
    fclose(dump);
    puts("PASS legacy discovery, moved table, repeated reads, duplicates, bounds and cancellation");
}
