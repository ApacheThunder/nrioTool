#ifndef NRIO_FINISH_TEST
#include <nds.h>
#endif
// Build the same checked save replacement and bank conflict logic as XuluMenu.
// The only reachable hardware operations here are guarded reads and FAT I/O.
#define XULU_BRIDGE
#define XULU_SAVE_DEVICE "cart:"
#define XULU_BANK_ROOT "cart:/dsystem/"
#define XULU_IRAI_PREVIEW
#define XULU_IRAI_WRITE
#include "../../../XuluMenu/arm9/source/native/save-files.c"
#include "save-snapshot.h"
#include "file-browser/save-export.h"
#include "finish-save.h"

#ifndef NRIO_FINISH_TEST
#include "bank-setup.h"
#include "cart/slot1-watch.h"
#include "udisk/menu/udisk-setup.h"
#include "../../nrio-driver/card/bus.h"
#include "../../nrio-driver/ftl/state.h"

bool bank_open(struct bank_device *d)
{
    *d=(struct bank_device){.pages=nrio_pages_per_block,.data_base=nrio_nand_data_base,
        .table=nrio_block_table_address,.read=nrio_bank_page};
    return nrio_slot1_allowed() && !nrio_bus_fault;
}

// nrio_read_save_window selects the two standard EEPROM registers on every read.
bool xulu_sram_select_standard_eeprom(const struct xulu_sram_bus *bus)
{
    (void)bus;
    return nrio_slot1_allowed() && !nrio_bus_fault;
}
bool xulu_sram_read(const struct xulu_sram_bus *bus,uint8_t *data)
{
    (void)bus;
    return nrio_read_save_window(data) && !nrio_bus_fault && nrio_slot1_allowed();
}
#endif

static bool clean_path(const char *path)
{
    char side[XULU_SAVE_PATH_BYTES+24];
    const char *suffix[]={".xulu-new",".xulu-old"};
    for (unsigned i=0;i<2;i++) {
        bool found;
        int n=snprintf(side,sizeof side,"%s%s",path,suffix[i]);
        if (n<0 || n>=(int)sizeof side || !regular_or_missing(side,&found) || found) return false;
    }
    return true;
}

// Compare against the SD snapshot, including bytes beyond SRAM and the journal prefix.
static bool unchanged(const char *folder,const char *name,const char *live,bool required)
{
    char backup[80];
    snprintf(backup,sizeof backup,"%s/%s",folder,name);
    bool a,b;
    if (!regular_or_missing(live,&a) || !regular_or_missing(backup,&b) || a!=b) return false;
    if (!a) return !required;
    FILE *f=fopen(backup,"rb");
    if (!f) return false;
    bool ok=save_tail(live,0,f,true);
    return !fclose(f) && ok;
}

static bool finish_reviewed(const struct snapshot_result *snap)
{
    struct save_context c={0};
    bool banked;
    if (!snap->stable_sram || snap->warnings || !clean_path(journal) ||
        !read_record(&c.owner) || !xulu_parse_record(c.owner.bytes,record_bytes(&c.owner),c.path,&banked) ||
        banked!=snap->banked || strcmp(c.path,snap->owner) ||
        !unchanged(snap->folder,"LASTSAVE.SDB",journal,true)) return false;
    c.bound=true;
    char live[XULU_SAVE_PATH_BYTES+5],path[80];
    snprintf(live,sizeof live,"cart:%s",c.path);
    if (!clean_path(live) || !unchanged(snap->folder,"SAVE00.BIN",live,false)) return false;
    if (banked) {
        char backup[XULU_SAVE_PATH_BYTES+24];
        snprintf(backup,sizeof backup,"%s.xulu-4m-bak",live);
        if (!snap->exported || !clean_path(backup) ||
            !unchanged(snap->folder,"SAVE01.BIN",backup,false)) return false;
        snprintf(path,sizeof path,"%s/EXPORT.SAV",snap->folder);
        return finish_banked(&c,path);
    }
    uint8_t *data=malloc(BANK_BYTES);
    if (!data) return false;
    bool ok=true;
    for (int i=0;i<2 && ok;i++) {
        snprintf(path,sizeof path,"%s/SRAM%d.BIN",snap->folder,i);
        ok=xulu_sram_read(NULL,data) && matches_file(path,data,BANK_BYTES,NULL);
    }
    if (ok) {
        snprintf(path,sizeof path,"%s/SRAM0.BIN",snap->folder);
        ok=matches_file(path,data,BANK_BYTES,NULL);
    }
    // A floating low bus must never overwrite a save. For an erased window
    // XuluMenu preserves and verifies any populated file already on disk.
    if (ok) {
        size_t i=0;
        while (i<BANK_BYTES && !data[i]) ++i;
        ok=i!=BANK_BYTES && publish_save(&c,data,BANK_BYTES) && clear_pending(&c);
    }
    free(data);
    return ok;
}

#ifndef NRIO_FINISH_TEST
static struct snapshot_result snap;
bool nrio_review_pending(bool banked,char folder[48],char owner[256])
{
    memset(&snap,0,sizeof snap);
    if (!nrioTool_mount_report_cart()) return false;
    struct bank_device device;
    bool ok=bank_open(&device) && nrio_snapshot(&snap,&device,NULL) &&
        snap.owner[0] && snap.banked==banked && snap.stable_sram && !snap.warnings &&
        (!banked || snap.exported) && nrio_slot1_allowed() && !nrio_bus_fault;
    nrioTool_unmount_setup_cart();
    strcpy(folder,snap.folder);
    strcpy(owner,snap.owner);
    if (!ok) snap.folder[0]=0;
    return ok;
}
bool nrio_finish_reviewed(void)
{
    if (!snap.folder[0] || !nrio_slot1_allowed() || !nrioTool_mount_setup_cart()) return false;
    bool ok=finish_reviewed(&snap) && !nrio_bus_fault && nrio_slot1_allowed();
    nrioTool_unmount_setup_cart();
    snap.folder[0]=0;
    return ok;
}
#endif
