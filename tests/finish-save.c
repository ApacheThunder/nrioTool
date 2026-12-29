#define _POSIX_C_SOURCE 200809L
#define NRIO_FINISH_TEST
#include "diagnostics/finish-save.c"
#include <assert.h>
static uint8_t ram[BANK_BYTES],disk[BANK_SAVE_BYTES],record[XULU_SAVE_RECORD_BYTES];
static unsigned reads;
static bool unstable;
bool xulu_sram_select_standard_eeprom(const struct xulu_sram_bus *bus) { (void)bus; return true; }
bool xulu_sram_read(const struct xulu_sram_bus *bus,uint8_t *out) {
    (void)bus; memcpy(out,ram,sizeof ram);
    if (unstable && ++reads==2) out[11]^=1;
    return true;
}
bool bank_open(struct bank_device *d) {memset(d,0,sizeof *d);return true;}
bool bank_lookup(const struct bank_device *d,struct bank_pair *pair) {
    (void)d;memset(pair,0,sizeof *pair);return true;
}
enum bank_state bank_read(const struct bank_device *d,const struct bank_pair *p,unsigned i,uint8_t *data) {
    (void)d;(void)p;memset(data,0x70+i,BANK_BYTES);return BANK_DATA;
}
bool bank_verify_worker(void) {return false;}
static void put(const char *path,const void *data,size_t n) {
    FILE *f=fopen(path,"wb");assert(f && fwrite(data,1,n,f)==n && !fclose(f));
}
static struct snapshot_result snap={.folder="sd:/SNAP002",.owner="/Mario Kart DS.SAV",.stable_sram=true};
static const char *live="cart:/Mario Kart DS.SAV";
static void stage(void) {
    size_t n=snap.banked ? xulu_bank_record(snap.owner,record) : xulu_stock_save_record(snap.owner,record);
    assert(n);
    put(journal,record,n);
    put("sd:/SNAP002/LASTSAVE.SDB",record,n);
    put("sd:/SNAP002/SRAM0.BIN",ram,sizeof ram);
    put("sd:/SNAP002/SRAM1.BIN",ram,sizeof ram);
}
int main(void) {
    assert(!mkdir("cart:",0700) && !mkdir("cart:/dsystem",0700));
    assert(!mkdir("sd:",0700) && !mkdir(snap.folder,0700));
    memset(ram,255,sizeof ram);
    stage();
    assert(finish_reviewed(&snap) && access(journal,F_OK) && matches_file(live,ram,sizeof ram,NULL));
    memset(disk,0x57,sizeof disk);
    put(live,disk,sizeof disk);
    put("sd:/SNAP002/SAVE00.BIN",disk,sizeof disk);
    stage();
    assert(finish_reviewed(&snap) && access(journal,F_OK) && matches_file(live,disk,sizeof disk,NULL));
    memset(ram,0x44,sizeof ram);stage();
    unstable=true;
    assert(!finish_reviewed(&snap) && !access(journal,F_OK));
    unstable=false;
    put("sd:/SNAP002/LASTSAVE.SDB",record,3);
    assert(!finish_reviewed(&snap) && !access(journal,F_OK));stage();
    put(live,disk,2);
    assert(!finish_reviewed(&snap) && !access(journal,F_OK));put(live,disk,sizeof disk);
    put("cart:/Mario Kart DS.SAV.xulu-new",ram,1);
    assert(!finish_reviewed(&snap) && !access(journal,F_OK));
    assert(!unlink("cart:/Mario Kart DS.SAV.xulu-new"));
    memset(ram,0,sizeof ram);stage();
    assert(!finish_reviewed(&snap) && !access(journal,F_OK));
    memset(ram,0x44,sizeof ram);stage();
    assert(finish_reviewed(&snap) && access(journal,F_OK));
    memcpy(disk,ram,BANK_BYTES);
    assert(matches_file(live,disk,sizeof disk,NULL));
    put("sd:/SNAP002/SAVE00.BIN",disk,sizeof disk);
    snap.banked=snap.exported=true;stage();
    put("sd:/SNAP002/EXPORT.SAV",disk,sizeof disk);
    assert(!finish_reviewed(&snap) && !access(journal,F_OK));
    memset(disk,0x70,BANK_BYTES);memset(disk+BANK_BYTES,0x71,BANK_BYTES);
    put("sd:/SNAP002/EXPORT.SAV",disk,sizeof disk);
    assert(finish_reviewed(&snap) && access(journal,F_OK) && matches_file(live,disk,sizeof disk,NULL));
    puts("PASS blank and populated SRAM, changed journal, unstable memory, sidecars, extended and banked saves");
}
