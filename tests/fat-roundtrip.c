// Run only on a throwaway image in fat-roundtrip.sh. Clone the image in RAM.
#include "diagnostics/fat-audit.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *image;
static unsigned count;
static bool get(uint32_t n,uint8_t *b) {assert(n<count);memcpy(b,image+512*n,512);return true;}
static bool set(uint32_t n,const uint8_t *b) {assert(n<count);memcpy(image+512*n,b,512);return true;}
int main(void)
{
    FILE *f=fopen("test.img","rb");
    assert(f && !fseek(f,0,SEEK_END));
    count=ftell(f)/512;
    assert(count && count<=262144 && !fseek(f,0,SEEK_SET));
    image=malloc(count*512);
    assert(image && fread(image,512,count,f)==count && !fclose(f));
    struct fa_io io={count,42,false,get,set,NULL};
    struct fa_volume v;
    assert(fa_scan(&io,&v,stdout,true) && !v.errors && !v.differ && v.result.files==2);
    // Remove a link in a file, preserving the neighbour for packed FAT12.
    unsigned c=2;
    while (c<v.limit && v.mark[c]!=1) ++c;
    assert(c<v.limit);
    uint8_t *entry=image+v.start*512+c*v.bits/8;
    if (v.bits==12) {
        entry[0]&=c%2?15:0;
        entry[1]&=c%2?0:240;
    } else {
        entry[0]=entry[1]=0;
        if (v.bits==32) { entry[2]=0; entry[3]&=240; }
    }
    fa_free(&v);
    assert(fa_scan(&io,&v,NULL,false) && v.eligible && v.differ==1);
    assert(fa_backup(&io,&v,"UNDO.BIN"));
    assert(fa_apply(&io,&v,"UNDO.BIN",false,false)==FA_DONE);
    fa_free(&v);
    assert(fa_scan(&io,&v,NULL,false) && !v.errors && !v.differ && !v.result.lost);
    fa_free(&v);
    f=fopen("fixed.img","wb");
    assert(f && fwrite(image,512,count,f)==count && !fclose(f));
    free(image);
}
