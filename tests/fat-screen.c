// Exercise the actual screen, journal files and write decisions on a mock bus.
#include <assert.h>
#include "diagnostics/fat-screen.c"
#include "udisk/runtime.h"

u32 nrio_nand_data_base=0x1000000,nrio_sector_capacity=3991808,nrio_block_table_address=0xf00000;
u32 nrio_cached_logical_page,nrio_bus_fault;
bool nrio_browser_ecc;
struct nrio_read_stats nrio_reads;
static bool granted, writable, idle, present=true, opened, weak, unmapped, swap;
static unsigned written,button,accepts,mode;
static uint8_t volume[512][512];
static char last_title[80],last_body[256],summary[256];
static unsigned first_fat,second_fat;
static bool stage(void *ctx,uint32_t n,uint32_t count,const uint8_t *data)
{
    (void)ctx;assert(n+count<=512);memcpy(volume[n],data,count*512);return true;
}
static bool read_test(unsigned sec,unsigned n,void *dst)
{
    assert(opened && nrio_browser_ecc && n==1 && sec<512);
    ++nrio_reads.checked;
    if (weak) ++nrio_reads.corrected;
    memcpy(dst,volume[sec],512);
    return true;
}
static bool write_test(unsigned sec,unsigned n,const void *src)
{
    assert(opened && idle && writable && granted && !weak && !unmapped && n==1 && sec==first_fat);
    ++written;
    memcpy(volume[sec],src,512);return true;
}
static const DISC_INTERFACE iface={read_test,write_test};
void TopDebugOverlayBegin(void) {}
void TopDebugOverlayEnd(void) {}
void WorkspaceEnd(void) {}
void OperationPage(bool top,const char *title,const char *body,const char *a,const char *b)
{
    (void)a;(void)b;
    unsigned rows=1;
    for(const char *s=body;*s;s++) if(*s=='\n')++rows;
    assert(rows<=7);
    if (top && !strcmp(title,"Filesystem recheck")) strcpy(summary,body);
    if (!top) {strcpy(last_title,title);strcpy(last_body,body);}
}
unsigned keysDown(void)
{
    if (!strcmp(last_title,"Check filesystem")) {
        unsigned key=button;button=KEY_B;
        if (key==KEY_X) assert(strstr(last_body,"Review FAT repair"));
        if (key==KEY_R) assert(strstr(last_body,"Review undo"));
        return key;
    }
    return !strcmp(last_title,"Reading filesystem")?0:KEY_B;
}
bool nrio_slot1_allowed(void){return present;}
bool nrio_slot1_changed(void){return !present;}
bool nrio_cart_probe_is_foreign(void){return false;}
bool nrio_fat_save_idle(void){assert(!opened);return idle;}
bool nrio_wait_write_keys(void)
{
    ++accepts;
    if (swap) volume[second_fat][22]^=1;
    return granted;
}
bool nrio_open_cart_view(enum nrio_raw_mode m,struct nrio_raw_info *out)
{
    assert(m==NRIO_RAW_MAIN_READ && !opened);
    out->nand_id=0x2555d5ec;out->sectors=0x400000;return true;
}
bool nrio_recovery_read(uint32_t n,uint32_t count,void *dst)
{
    assert(n>=0xf00000/512 && n<0x1000000/512 && count==1);
    memset(dst,7,512);return true;
}
void nrio_recovery_shutdown(void){}
bool nrio_lookup_mapped_sector(u32 s,u32 *at) {*at=nrio_nand_data_base+512*s;return !unmapped;}
enum nrio_cart_filesystem nrioTool_check_report_filesystem(struct nrio_fat_check *f)
{
    *f=(struct nrio_fat_check){.map_address=nrio_block_table_address};
    return mode?NRIO_CART_FS_NO_MAP:NRIO_CART_FS_READY;
}
const DISC_INTERFACE *nrioTool_open_cart_sectors(bool w)
{
    assert(!opened); writable=w; opened=true; return &iface;
}
void nrioTool_close_cart_sectors(void){assert(opened); opened=false;}
const char *nrio_legacy_mount(void){assert(mode);opened=true;return "Legacy";}
void nrio_legacy_unmount(void){opened=false;}
bool nrio_legacy_sector(uint32_t n,uint8_t *out){return read_test(n,1,out);}
uint32_t nrio_legacy_sectors(void){return nrio_sector_capacity;}

static void run(unsigned key,const char *title)
{
    button=key;
    nrio_fat_screen();
    if(strcmp(title,last_title)) fprintf(stderr,"%s instead of %s: %s\n",last_title,title,last_body);
    assert(!strcmp(title,last_title) && !nrio_browser_ecc && !opened);
}
int main(void)
{
    uint8_t workspace[UDISK_FORMAT_WORKSPACE_BYTES];
    const struct udisk_format_io out={NULL,stage};
    assert(udisk_format_volume(&out,nrio_sector_capacity,workspace));
    first_fat=volume[0][14];
    second_fat=first_fat+volume[0][22];
    unsigned root=second_fat+volume[0][22];
    assert(!memcmp(volume[root],volume[0]+43,11) && volume[root][11]==8);
    uint8_t *entry=volume[root]+32;
    memcpy(entry,"GAME    SAV",11);
    entry[26]=2;entry[28]=3;
    volume[second_fat][4]=volume[second_fat][5]=255;
    run(KEY_B,"Check filesystem");
    run(KEY_X,"Check saves first");assert(!accepts && !written);
    idle=true;
    run(KEY_X,"Review FAT repair");assert(accepts==1 && !written);
    granted=swap=true;
    run(KEY_X,"Repair stopped");assert(!written);
    swap=false;volume[second_fat][22]^=1;
    weak=true;run(KEY_B,"Check filesystem");assert(!strstr(last_body,"Review FAT repair"));
    weak=false;unmapped=true;run(KEY_B,"Scan stopped");
    unmapped=false;mode=1;run(KEY_B,"Check filesystem");assert(!strstr(last_body,"Review FAT repair"));
    mode=0;run(KEY_X,"Repair verified");assert(written==1 && volume[first_fat][4]==255);
    assert(strstr(summary,"Before\t1\nAfter\t0"));
    run(KEY_B,"Check filesystem");
    assert(strstr(last_body,"Previous repair matches.") && strstr(last_body,"Review undo"));
    run(KEY_R,"Undo verified");assert(written==2 && !volume[first_fat][4]);
    assert(strstr(summary,"Before\t0\nAfter\t1"));
    puts("PASS end-to-end FAT UI, idle guard, cancel, stale source, ECC, missing mapping, legacy isolation, repair and undo");
}
