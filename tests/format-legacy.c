/* Replay Quick Format in RAM. Optional input is a read-only interleaved
 * capture of blocks 0..1115. Uncaptured blocks are simulated as erased. */
#include "udisk/format-native.h"
#include "udisk/menu/format-check.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { PAGE=2048, RECORD=2112, PAGES=128, BLOCKS=8192, MAP=60*PAGES, DATA=64*PAGES };
static FILE *capture;
static bool bad_tag;
static unsigned erased[BLOCKS], mutations, fail_page, changed, change_read, reads;
static unsigned written[1024], used;
static uint8_t image[1024][RECORD];

static bool read_page(void *ctx,uint32_t page,uint8_t *out)
{
    (void)ctx;
    assert(page<BLOCKS*PAGES);
    if (page==fail_page) return false;
    memset(out,255,RECORD);
    if (erased[page/PAGES]) {
        for (unsigned i=0;i<used;i++) if (written[i]==page) memcpy(out,image[i],RECORD);
        return true;
    }
    if (page/PAGES>=1116) return true;
    if (capture) {
        assert(!fseek(capture,(long)page*RECORD,SEEK_SET));
        assert(fread(out,1,RECORD,capture)==RECORD);
    } else {
        memset(out,0x5c,PAGE);
        memset(out+PAGE,0,20);
        out[PAGE]=4;
        out[PAGE+1]=(page%128)/8;
        out[PAGE+4]=(page/PAGES-8)&255;
        out[PAGE+5]=(page/PAGES-8)>>8;
    }
    if (bad_tag && page>=MAP+64 && page<MAP+72) out[PAGE+2]=0x10;
    if (page==changed && ++reads>=change_read) out[PAGE+20]=0;
    return true;
}
static bool erase(void *ctx,uint32_t page)
{
    (void)ctx;
    assert(!(page%PAGES) && page>=MAP && page<BLOCKS*PAGES);
    assert(!erased[page/PAGES]);
    erased[page/PAGES]=1;
    mutations++;
    return true;
}
static bool program(void *ctx,uint32_t page,const uint8_t *record)
{
    (void)ctx;
    assert(used<1024 && erased[page/PAGES]);
    written[used]=page;
    memcpy(image[used++],record,RECORD);
    mutations++;
    return true;
}
int main(int argc,char **argv)
{
    if (argc>1) { capture=fopen(argv[1],"rb"); assert(capture); }
    const struct udisk_native_format_io io={NULL,read_page,erase,program,NULL};
    struct udisk_native_format_report r;
    for (int scenario=0;scenario<(capture?7:12);scenario++) {
        memset(erased,0,sizeof erased);
        mutations=used=reads=0;
        fail_page=scenario==1?MAP+67:0;
        changed=scenario==2?DATA-1:(scenario==3 || scenario==6)?MAP+66:scenario==4?DATA+44:0;
        change_read=scenario==3?2:scenario==6?3:1;
        uint32_t sectors=0x400000;
        if (scenario==5) sectors=0x300000; // Unsupported intermediate capacity.
        if (scenario>=7) sectors=0x40000u << (scenario-7);
        bad_tag=scenario==10; // A 128 MiB volume cannot address chunk 8192.
        if (bad_tag) sectors=0x40000;
        if (scenario==11) sectors=0x200000;
        bool ok=udisk_native_quick_format(&io,sectors,PAGES,&r);
        printf("case %d ok %d stage %d page %08X writes %u skipped %u\n",
               scenario,ok,r.stage,r.page,mutations,r.bad_blocks);
        if (argc>2) {
            assert(!ok && !mutations && r.stage==UDISK_FORMAT_CHECK && r.page==0x1f80);
            break;
        }
        if (scenario==1 || scenario==2 || scenario==3 || scenario==5 || bad_tag) {
            assert(!ok && r.stage==UDISK_FORMAT_CHECK && !mutations);
            continue;
        }
        if (scenario==6) {
            assert(!ok && mutations && r.stage==UDISK_FORMAT_MAP);
            assert(!erased[60] && !erased[61] && !erased[62] && !erased[63]);
            continue;
        }
        assert(ok && r.map_address==0xf00000 && erased[60] && !erased[61] && !erased[62] && !erased[63]);
        assert(!erased[59] && erased[64]==(scenario!=4) && r.bad_blocks<64);
        uint8_t block[RECORD];
        assert(read_page(NULL,MAP,block) && block[PAGE+7]==0xab);
        unsigned address=(block[30]*256u+block[31])*65536u;
        assert(read_page(NULL,address/PAGE+64,block) && nrio_format_matches(block,r.sectors,false));

    }
    if (capture) fclose(capture);
}
