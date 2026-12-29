// Replay with a local partial dump. No cartridge or ROM data in the test.
#include "diagnostics/legacy-nrio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static FILE *dump;
static struct legacy_volume v;
static int files, rejected, directories, fault, calls;
static uint32_t crc,bytes;
uint32_t nrio_update_crc32(uint32_t init,const uint8_t *buf,size_t n)
{
    return crc32(~init,buf,n)^UINT32_MAX;
}
static bool raw(uint32_t lba,uint32_t count,void *dst)
{
    if (fseek(dump,512L*lba,SEEK_SET) || fread(dst,512,count,dump)!=count) return false;
    if (fault==1 && ++calls==2) ((char*)dst)[0]^=1;
    return true;
}
static bool b7(uint32_t addr,uint32_t *out)
{
    assert(addr>=0x2000000 && !(addr%512));
    unsigned off=addr-0x2000000;
    if (off>=3*LEGACY_CHUNK || !raw((legacy_offsets[off/LEGACY_CHUNK]+off%LEGACY_CHUNK)/512,1,out))
        return false;
    if (fault==2) out[0]=0xffffffff;
    if (fault==3 && ++calls==2) out[0]^=0x4000;
    return true;
}
static bool replay_file(const struct legacy_entry *e)
{
    struct legacy_file file;
    static uint8_t buf[32769];
    if (!legacy_file_open(&v,e,&file)) return false;
    for (unsigned pass=0;pass<2;pass++) {
        file.position=0;
        uint32_t hash=0;
        int n;
        while ((n=legacy_file_read(&v,&file,buf,pass?32768:sizeof buf))>0)
            hash=crc32(hash,buf,n);
        assert(n==0 && file.position==e->bytes);
        if (pass) assert(crc==hash);
        crc=hash;
        bytes=file.position;
    }
    free(file.chain);
    return true;
}
static void walk(unsigned first,unsigned depth)
{
    assert(depth<20);
    struct legacy_entry *entries=calloc(LEGACY_LIMIT,sizeof *entries);
    assert(entries);
    int n=legacy_list(&v,first,entries);
    assert(n>=0);
    for (int i=0;i<n;i++) {
        struct legacy_entry *e=entries+i;
        if (e->directory) {
            directories++;
            walk(e->first,depth+1);
        } else {
            bytes=crc=0;
            if (replay_file(e)) {
                assert(bytes==e->bytes);
                printf("%u %08x\n",bytes,crc);
                files++;
            } else {
                assert(!strcmp(e->name,"NRIO.DAT") || !strcmp(e->name,"INDEXTAB.SDB") ||
                       !strcmp(e->name,"LASTSAVE.SDB"));
                rejected++;
            }
        }
    }
    free(entries);
}
int main(int argc,char **argv)
{
    assert(argc==2);
    dump=fopen(argv[1],"rb");
    assert(dump);
    v.capacity=0x400000;
    v.raw=raw;
    v.b7=b7;
    for (fault=1;fault<=3;fault++) {
        calls=0;
        assert(!legacy_open(&v,false));
    }
    fault=0;
    for (int mode=0; mode<2; mode++) {
        files=rejected=directories=0;
        assert(legacy_open(&v,mode));
        walk(0,0);
        fprintf(stderr,"mode %d: %d directories, %d exports, %d rejected\n",mode,directories,files,rejected);
        assert(directories==29 && v.single_fat);
        if (v.map_pages==4) assert(files==351 && !rejected);
        else assert(files==347 && rejected==1);
        struct legacy_entry probe={.first=2,.bytes=131072};
        v.fat[0][2]=3; v.fat[0][3]=65535;
        v.fat[1][2]=0; v.fat[1][3]=65535;
        assert(!replay_file(&probe));
        v.fat[1][2]=4;
        assert(!replay_file(&probe));
        v.fat[0][2]=v.fat[1][2]=2;
        struct legacy_entry loop={.first=2,.bytes=131072};
        assert(!replay_file(&loop));
    }
    fclose(dump);
    return 0;
}
