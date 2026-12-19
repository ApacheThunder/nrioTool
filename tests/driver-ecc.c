/* Replay the normal DLDI read stack with a synthetic page and spare. */
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "ftl/state.h"
#include "nand/checked_read.h"
#include "dldi/iointerface.h"
static unsigned reads, transient;
static u32 original[512],raw[512];
static u8 spare[64],out[2052] __attribute__((aligned(4))),map[64];
void nrio_load_zone(void){assert(0);}
u8 nrio_find_free_block(void){assert(0);return 0;}
void nrio_select_physical_page(u32 block,u32 page){assert(!block&&!page);}
void nrio_page_operation(u32 op){
    if(op==NRIO_PAGE_READ_SPARE)memcpy(nrio_spare,spare,64);
    else{
        assert(op==NRIO_PAGE_READ_RAW_SECTOR);
        ++reads;
        memcpy(nrio_read_buffer,raw+128*nrio_sector_in_page,512);
        if (transient) { nrio_read_buffer[0]^=3; --transient; }
    }
}
static void reset(void){
    nrio_logical_block_map=map;
    nrio_pending_logical_block=255;
    nrio_cached_logical_page=UINT32_MAX;
    nrio_page_in_block_mask=127;
    nrio_sectors_per_block_shift=7;
    nrio_sector_capacity=512;
    nrio_bus_fault=0;
    memcpy(raw,original,2048);
    memset(spare,255,64);
    for(unsigned i=0;i<4;i++)for(unsigned j=4;j<=12;j+=4)
        nrio_fifo_ecc((const u8 *)(raw+128*i),spare+16*i+j);
}
int main(void){
    nrio_browser_ecc = true;
    for(unsigned i=0;i<512;i++)original[i]=(i*0x1943285u)^0x7799;
    for(unsigned i=0;i<4096;i++){
        reset();
        raw[i/32]^=1u<<(i%32);
        assert(DLDI_ReadSectors(0,1,out+(i%4)) && !memcmp(out+i%4,original,512));
    }
    reset();
    for(unsigned i=0;i<4;i++)raw[128*i+17]^=1u<<i;
    spare[8]^=1;
    assert(DLDI_ReadSectors(0,4,out+1) && !memcmp(out+1,original,2048));
    assert(nrio_reads.checked==4100 && nrio_reads.corrected==4100 && !nrio_reads.failed);
    nrio_reads=(struct nrio_read_stats){0};
    reset(); reads=0; transient=2;
    assert(DLDI_ReadSectors(0,1,out) && reads==3 && !memcmp(out,original,512));
    assert(nrio_reads.checked==1 && nrio_reads.retries==2 && !nrio_reads.failed);
    reset();reads=0;spare[4]^=1;spare[8]^=2;
    assert(!DLDI_ReadSectors(0,1,out) && reads==3);
    reset();raw[129]^=3;memset(out,0,2048);
    assert(!DLDI_ReadSectors(0,4,out) && !out[1024]);
    reset();spare[4]^=1;spare[8]^=1;spare[12]^=1;
    assert(DLDI_ReadSectors(0,1,out) && !memcmp(out,original,512));
    assert(nrio_reads.checked==5 && nrio_reads.retries==6 && nrio_reads.failed==2);
    assert(nrio_reads.code_bits==1 && !nrio_reads.corrected);
    puts("PASS corrected data, ECC bits, rereads and exhausted checks counted separately");
    memset(original,255,2048);reset();
    assert(DLDI_ReadSectors(0,4,out) && !memcmp(out,original,2048));
    puts("PASS 4096 data bits, unaligned output, multi-sector, ECC voting, faults and erased data");
}
