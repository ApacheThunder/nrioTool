#include "diagnostics/fat-audit.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "udisk/runtime.h"

static uint8_t image[1300][512];
static unsigned width, length, root, first, writes, failure, fault, stop, sectors;
static FILE *input;
static bool read_sector(uint32_t n,uint8_t *out)
{
    assert(n<sectors);
    if (n==fault) return false;
    if (input) return !fseek(input,n*512L,SEEK_SET) && fread(out,1,512,input)==512;
    if (n>=1300) memset(out,0,512); else memcpy(out,image[n],512);
    return true;
}
static bool write_sector(uint32_t n,const uint8_t *data)
{
    assert(!input && n>=1 && n<root);
    if (++writes==failure) return false;
    memcpy(image[n],data,512);
    return true;
}
static bool poll(uint32_t n) {return n!=stop;}
static struct fa_io io={0,0x2555d5ec,false,read_sector,write_sector,poll};
static void word(uint8_t *p,uint32_t n,unsigned bytes)
{
    for(unsigned j=0;j<bytes;j++) p[j]=n>>(8*j);
}
static void set(unsigned copy,unsigned c,unsigned n)
{
    uint8_t *p=(uint8_t *)image+512*(1+length*copy)+c*width/8;
    if (width==12) {
        n&=0xfff;
        if (c%2) n=(n<<4)|(p[0]&15); else n|=(p[1]&240)<<8;
        word(p,n,2);
    } else word(p,n,width/8);
}
static void both(unsigned c,unsigned n){set(0,c,n);set(1,c,n);}
static void fixture(unsigned bits)
{
    memset(image,0,sizeof image);
    width=bits;
    length=bits==12?10:bits==16?24:520;
    root=1+2*length;
    first=bits==32?3:2;
    sectors=io.capacity=root+1+(bits==12?3000:bits==16?5500:66000);
    uint8_t *b=image[0];
    word(b+11,512,2); b[13]=1; b[14]=1;b[16]=2;b[21]=248;
    word(b+32,sectors,4);word(b+510,0xaa55,2);
    if (bits==32) {word(b+36,length,4); b[44]=2;both(2,0xfffffff);}
    else {b[17]=16;word(b+22,length,2);}
    both(0,0xfffffff8);both(1,0xffffffff);
    both(first,first+1);both(first+1,0xffffffff);
    memcpy(image[root],"TEST    SAV",11);
    image[root][26]=first;word(image[root]+28,900,4);
    writes=failure=fault=stop=UINT32_MAX;
    writes=0;
}
static struct fa_volume v;
static void scan(void)
{
    fa_free(&v);
    assert(fa_scan(&io,&v,NULL,false));
}
static void test(unsigned bits)
{
    fixture(bits);
    scan();
    assert(!v.differ && !v.errors && !v.result.lost && v.result.files==1 && !writes);
    if (bits==32) {
        image[0][40]=129;
        set(0,first,0);
        scan();
        assert(!v.differ && !v.errors && !v.mirrored && !v.eligible);
        fixture(bits);
    }
    // Complementary missing links in the two copies.
    set(0,first,0);set(1,first+1,0);
    scan();
    assert(v.differ==2 && v.eligible);
    io.legacy=true;
    assert(!fa_backup(&io,&v,"no"));
    io.legacy=false;
    assert(fa_backup(&io,&v,"undo") && !writes && !fa_backup(&io,&v,"undo"));
    struct fa_plan plan;
    assert(fa_inspect(&io,&v,"undo",&plan)==FA_ORIGINAL && plan.original==2 && !plan.repaired);
    io.identity++;
    assert(fa_apply(&io,&v,"undo",false,false)==FA_CONFLICT && !writes);
    io.identity--;
    image[1][107]^=4;
    assert(fa_apply(&io,&v,"undo",false,false)==FA_CONFLICT && !writes);
    image[1][107]^=4;
    failure=2;
    assert(fa_apply(&io,&v,"undo",false,false)==FA_REVERTED);
    scan(); assert(v.eligible && v.differ==2);
    failure=0;
    assert(fa_apply(&io,&v,"undo",false,false)==FA_DONE);
    scan(); assert(!v.differ && !v.errors && !v.result.lost);
    assert(fa_inspect(&io,&v,"undo",&plan)==FA_REPAIRED && !plan.original && plan.repaired==2);
    image[root][1]='Q';scan();
    assert(fa_apply(&io,&v,"undo",true,true)==FA_CONFLICT);
    image[root][1]='E';scan();
    assert(fa_apply(&io,&v,"undo",true,false)==FA_DONE);
    scan();assert(v.differ==2);
    // The first sector was written, then the console lost power.
    set(0,first,first+1);scan();
    assert(fa_inspect(&io,&v,"undo",&plan)==FA_INTERRUPTED && plan.original==1 && plan.repaired==1);
    assert(fa_apply(&io,&v,"undo",false,false)==FA_DONE);
    scan();assert(fa_inspect(&io,&v,"undo",&plan)==FA_REPAIRED);
    set(1,first+1,0);scan();
    assert(fa_apply(&io,&v,"undo",true,false)==FA_DONE);
    scan();assert(v.differ==2);
    assert(!truncate("undo",16) && fa_apply(&io,&v,"undo",false,false)==FA_CONFLICT);
    assert(!unlink("undo"));
    fixture(bits);
    set(1,first,first+3); scan(); assert(!v.eligible && v.conflict);
    both(first,first+1); both(first+1,first);scan();assert(v.result.loops==1);
    both(first+1,0xffffffff);
    memcpy(image[root]+32,image[root],32);image[root][32]='B';
    scan();assert(v.result.shared);
    fixture(bits);image[root][28]=3;image[root][29]=0;scan();assert(v.result.sizes);
    fixture(bits);both(first+1,1);scan();assert(v.result.invalid);
    fixture(bits);both(first+2,first+3);both(first+3,0xffffffff);
    memset(image[root+3],37,512);memset(image[root+4],52,512);
    scan();assert(v.result.lost==2);
    unsigned count=0;
    char name[48];
    snprintf(name,sizeof name,"./C%07X.CHK",first+2);
    assert(fa_recover(&io,&v,".",&count) && count==1);
    FILE *f=fopen(name,"rb");
    assert(f && fgetc(f)==37 && !fseek(f,512,SEEK_SET) && fgetc(f)==52 && !fclose(f));
    assert(!fa_recover(&io,&v,".",&count) && !unlink(name));
    fixture(bits);fault=root+1;
    scan();assert(!v.errors);
    fa_free(&v);assert(!fa_scan(&io,&v,NULL,true));
    fault=UINT32_MAX;stop=root;fa_free(&v);assert(!fa_scan(&io,&v,NULL,false) && !writes);
    fixture(bits);image[0][13]=63;fa_free(&v);assert(!fa_scan(&io,&v,NULL,false));
    printf("PASS FAT%u scan, repair, interruption, rollback, conflicts, loops, ownership, orphans and read faults\n",bits);
}
static bool stage(void *ctx,uint32_t n,uint32_t count,const uint8_t *data)
{
    (void)ctx;assert(n+count<1300);memcpy(image[n],data,count*512);return true;
}
int main(int argc,char **argv)
{
    stop=fault=UINT32_MAX;
    if (argc>1) {
        input=fopen(argv[1],"rb");assert(input && !fseek(input,0,SEEK_END));
        sectors=io.capacity=ftell(input)/512;
        io.legacy=argc>2;io.write=NULL;
        if (!fa_scan(&io,&v,stdout,false)) {fprintf(stderr,"%s\n",v.failure);return 1;}
        assert(!io.legacy || !v.eligible);
        fa_free(&v);fclose(input);return 0;
    }
    test(12);test(16);test(32);
    stop=fault=UINT32_MAX;
    uint8_t workspace[UDISK_FORMAT_WORKSPACE_BYTES];
    const struct udisk_format_io out={NULL,stage};
    for(unsigned size=1;size<=8;size*=2) {
        sectors=io.capacity=(size*16-2)*62*512-62*128;
        assert(udisk_format_volume(&out,sectors,workspace));scan();
        assert(!v.differ && !v.errors && !v.result.lost);
        uint32_t lba;
        assert(udisk_format_aligned_32k(&out,sectors,workspace,&lba));scan();
        assert(!v.differ && !v.errors && !v.result.lost);
    }
    fa_free(&v);
    puts("PASS native 32 and 64 KiB formatter output");
}
