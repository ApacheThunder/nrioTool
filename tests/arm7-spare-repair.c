// Replay an interleaved DS-Linker block in RAM. Never open the input for writing.
#include "recovery_nand/raw_nand.h"
#include "recovery_nand/recovery.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
#define BLOCK NRIO_RAW_WORKSPACE_BYTES
static u8 original[BLOCK], good[BLOCK], media[BLOCK], work[BLOCK], backup[BLOCK];
static unsigned row, erases;
static bool fail_verify;
bool nand_load_page(u32 page, bool spare) {
    (void)spare;
    assert(page < 128);
    row=page;
    return true;
}
bool nand_read_sector(u32 col, u8 *out) {
    memcpy(out,media+row*PAGE_RECORD_SIZE+col*512,512);
    return true;
}
bool nand_read_spare(u8 *out) {
    memcpy(out,media+row*PAGE_RECORD_SIZE+PAGE_SIZE,64);
    if (fail_verify && erases && row==5) out[55]^=128;
    return true;
}
bool nand_erase_block(u32 page) {
    assert(page==0);
    erases++;
    memset(media,255,BLOCK);
    return true;
}
bool nand_program_page(u32 page, const u8 *in) {
    assert(page<128 && erases==1);
    memcpy(media+page*PAGE_RECORD_SIZE,in,PAGE_RECORD_SIZE);
    return true;
}
static unsigned spare(unsigned page) { return page*PAGE_RECORD_SIZE+PAGE_SIZE; }
static void reset(void) {
    memcpy(media,good,BLOCK);
    erases=0;
    fail_verify=false;
}
static struct nrio_raw_write_error error;
static void reject(void) {
    assert(!prepare_banner_spare_restore(128,work,&error));
    assert(!nrio_arm7_repair_page() && !install_sd_banner(128,work,&error) && !erases);
}
int main(int argc,char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb");
    assert(f && fread(original,1,BLOCK,f)==BLOCK && !fclose(f));
    memcpy(good,original,BLOCK);
    assert(original[spare(5)+55]==0x99 && original[spare(1)+55]==0x19);
    good[spare(5)+55]=0x19;
    reset();
    reject();
    unsigned pages[]={1,4,5};
    for(unsigned i=0;i<3;i++) {
        unsigned page=pages[i], pos=spare(page)+55;
        reset();
        media[pos]^=128;
        if (page==5) assert(!memcmp(media,original,BLOCK));
        assert(prepare_banner_spare_restore(128,work,&error));
        assert(nrio_arm7_repair_page()==page && nrio_recovery_backup_pages()==128);
        for(unsigned j=0;j<128;j++)
            assert(nrio_recovery_copy_backup_page(j,backup+j*PAGE_RECORD_SIZE,backup+spare(j)));
        assert(!memcmp(backup,media,BLOCK) && !erases);
        assert(install_sd_banner(128,work,&error) && erases==1);
        assert(!memcmp(media,good,BLOCK));
        discard_live_safe_mode();
        erases=0;
        assert(prepare_block0_restore(128,work,backup,&error));
        assert(install_block0_restore(128,work,&error));
        assert(!memcmp(media,backup,BLOCK) && erases==1);
        reset(); media[pos]^=8; reject(); // valid alternative signal
        reset(); media[pos]^=129; reject();
        reset(); media[pos]^=128; media[pos+1]^=1; reject();
        reset(); media[pos]^=128; media[spare(pages[(i+1)%3])+55]^=128; reject();
        reset(); media[pos]^=128; media[0x34200/2048*PAGE_RECORD_SIZE+0x200+0x6c]^=1; reject();
        reset(); media[pos]^=128;
        assert(prepare_banner_spare_restore(128,work,&error));
        media[BLOCK-1]^=1;
        assert(!install_sd_banner(128,work,&error) && !erases);
    }
    reset(); memcpy(media,original,BLOCK);
    assert(prepare_banner_spare_restore(128,work,&error));
    fail_verify=true;
    assert(!install_sd_banner(128,work,&error) && error.stage==NRIO_RAW_WRITE_VERIFY_DATA);
    puts("PASS DS-Linker ARM7 spare repair, verified backup, conflict, stale data and readback faults");
}
