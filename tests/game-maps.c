// Host-only replay. All mutations stay in the simulated game map window.
#include <stdio.h>
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "recovery/region-recovery.h"
#include "recovery_nand/raw_nand.h"
#include "udisk/menu/udisk-setup.h"
#include "udisk/format-native.h"
#include "native/retail-slot.h"
#include "cart/slot1-watch.h"
static bool read_page(void *,uint32_t,uint8_t *);
static bool erase_block(void *,uint32_t);
static bool nrio_srl_open(struct nrio_raw_info *);
static bool nrio_srl_format_check(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t *);
#define OperationPage(...) ((void)0)
#include "udisk/menu/game-maps.inc"

static uint8_t flash[4*GAME_BYTES], original[4*GAME_BYTES];
static unsigned erases, confirms, fault;
static uint32_t map[32768];
static uint8_t *record(uint32_t page) {
    assert(page>=GAME_FIRST && page<GAME_END);
    return flash+(page-GAME_FIRST)*PAGE_RECORD_SIZE;
}
static bool read_page(void *unused,uint32_t page,uint8_t *buf) {
    (void)unused;
    memcpy(buf,record(page),PAGE_RECORD_SIZE);
    return fault!=1;
}
static bool erase_block(void *unused,uint32_t page) {
    (void)unused;
    assert(confirms && page%128==0);
    ++erases;
    memset(record(page),255,GAME_BYTES);
    if (fault==5) record(page+127)[PAGE_SIZE]=0;
    return true;
}
static uint32_t capacity=0x400000, nand_id=1;
static bool nrio_srl_open(struct nrio_raw_info *info) {
    info->sectors=capacity;
    info->nand_id=nand_id;
    return true;
}
static bool nrio_srl_format_check(uint32_t table,uint32_t start,uint32_t bytes,uint32_t limit,uint32_t *hash) {
    assert(start+bytes<=limit && limit==0x300000);
    *hash=table;
    return fault!=2;
}
enum nrio_cart_filesystem nrioTool_check_report_filesystem(struct nrio_fat_check *fat) {
    *fat=(struct nrio_fat_check){.map_address=0xf00000};
    return fault==6 ? NRIO_CART_FS_NO_MAP : NRIO_CART_FS_READY;
}
bool nrio_slot1_changed(void) { return fault==7 && confirms; }
uint32_t nrio_recovery_pages_per_block(void) {return 128;}
void nrio_recovery_shutdown(void) {}
enum nrio_setup_target nrio_setup_target_for(const struct nrio_raw_info *info) {
    (void)info; return NRIO_SETUP_FORMAT;
}
struct nrio_boot_rom nrio_inspect_boot(uint32_t table,uint32_t sectors) {
    (void)table;(void)sectors;
    return (struct nrio_boot_rom){.kind=NRIO_BOOT_PATCHED,.address=0x20000,.size=0x14e40};
}
bool nrio_udisk_confirm(const char *title,const char *body,const char *action) {
    assert(strstr(title,"game maps") && strstr(action,"Clear") && strstr(body,"MAPS"));
    ++confirms;
    if (fault==9) ++nand_id;
    if (fault==3) record(GAME_FIRST+2*128+120)[7]^=1;
    if (fault==8) {
        char path[80];
        snprintf(path,sizeof path,"sd:/MAPS%03u/00300000.bin",confirms-1);
        FILE *f=fopen(path,"wb");assert(f && !fclose(f));
    }
    return fault!=4;
}
static bool rr(void *ctx,uint32_t addr,uint32_t *data,uint32_t *spare) {
    (void)ctx;
    uint8_t *p=record(addr/2048);
    memcpy(data,p,2048);memcpy(spare,p+2048,64);return true;
}
static bool ww(void *ctx,uint32_t addr,const uint32_t *data) {
    (void)ctx;memcpy(record(addr/2048),data,2048);return true;
}
static bool ee(void *ctx,uint32_t addr) {return erase_block(ctx,addr/2048);}
int main(int argc,char **argv) {
    if (argc>1) {
        FILE *f=fopen(argv[1],"rb");
        assert(f && !fseek(f,GAME_FIRST*PAGE_RECORD_SIZE,SEEK_SET));
        assert(fread(original,1,sizeof original,f)==sizeof original && !fclose(f));
    } else {
        for (unsigned i=0;i<512;i++) {
            uint8_t *s=original+i*PAGE_RECORD_SIZE+PAGE_SIZE;
            s[0]=4;s[4]=4+i/128;
            memset(s+20,255,44);
        }
        original[150*PAGE_RECORD_SIZE+PAGE_SIZE]=0;
    }
    for (unsigned i=0;i<32768;i++) map[i]=0x1000000+i*16384;
    const struct xulu_slot_io io={NULL,rr,ww,ee};
    memcpy(flash,original,sizeof flash);
    for(unsigned i=0;i<8;i++)
        assert(xulu_publish_stock_slot(&io,0x300000+i*0x20000,0x40000,0x1000000,0x80000000,map,2048)!=XULU_SLOT_OK);
    assert(!erases && nrio_game_maps(NULL)==NRIO_MAP_LEGACY && !confirms);
    for(fault=1;fault<=9;fault++) {
        memcpy(flash,original,sizeof flash);
        erases=0;
        assert(nrio_game_maps("sd:/")!=NRIO_MAP_READY);
        assert(erases==(fault==5));
    }
    fault=erases=0;
    memcpy(flash,original,sizeof flash);
    assert(nrio_game_maps("sd:/")==NRIO_MAP_READY && erases==2);
    assert(!memcmp(flash+GAME_BYTES,original+GAME_BYTES,GAME_BYTES));
    assert(!memcmp(flash+3*GAME_BYTES,original+3*GAME_BYTES,GAME_BYTES));
    assert(nrio_game_maps("sd:/")==NRIO_MAP_READY && erases==2);
    assert(xulu_publish_stock_slot(&io,0x300000,0x40000,0x1000000,0x80000000,map,2048)==XULU_SLOT_OK);
    uint32_t pair[2];
    assert(xulu_publish_pair(&io,0x40000,0x1000000,0x80000000,map,pair)==XULU_SLOT_OK);
    assert(nrio_game_maps(NULL)==NRIO_MAP_READY);
    if (argc==1) {
        for (capacity=0x40000; capacity<0x400000; capacity*=2) {
            memcpy(flash,original,sizeof flash);
            erases=0;
            assert(nrio_game_maps("sd:/")==NRIO_MAP_READY && erases==2);
        }
        puts("PASS legacy game map preparation on 128, 256, 512 and 1024 MiB images");
    }
    puts("PASS blocked slots, backup, cancel, faults, repair, 32 MiB and dual launch maps");
}
