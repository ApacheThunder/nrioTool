#include <nds.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <zlib.h>
#include "fat-screen.h"
#include "fat-audit.h"
#include "legacy-browser.h"
#include "cart/cart-probe.h"
#include "cart/slot1-watch.h"
#include "cart/cart-dldi.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "../../nrio-driver/ftl/mapping.h"
#include "../../nrio-driver/ftl/state.h"

static const DISC_INTERFACE *disk;
static struct fa_io io;
static struct fa_volume current,check;
static unsigned ticks;
static uint32_t physical_limit;
static bool writing;

static bool unreliable(void)
{
    return nrio_reads.corrected || nrio_reads.code_bits || nrio_reads.retries ||
           nrio_reads.failed || nrio_bus_fault;
}

static bool safe(void) { return nrio_slot1_allowed() && !nrio_slot1_changed(); }
static unsigned wait_key(unsigned mask)
{
    while (safe()) {
        swiWaitForVBlank();
        scanKeys();
        unsigned k=keysDown()&mask;
        if (k) return (k & KEY_B)?KEY_B:k;
    }
    return KEY_B;
}

static void notice(const char *heading,const char *text)
{
    OperationPage(false,heading,text,"A / B   Back",NULL);
    wait_key(KEY_A|KEY_B);
}

static bool progress(uint32_t lba)
{
    if (!safe()) return false;
    if (!(ticks++%128)) {
        char body[128];
        snprintf(body,sizeof body,"Logical sector %lu\n%u reads\nKeep power connected.",
                 (unsigned long)lba,ticks);
        OperationPage(false,writing?"Verifying filesystem":"Reading filesystem",body,
                      writing?"Please wait":"B   Cancel",NULL);
        scanKeys();
        if (!writing && (keysHeld()&KEY_B)) return false;
    }
    return true;
}

// The FTL validates zone tables at startup. Require a mapped sector inside
// the data area and check the translation again after the ECC-protected read.
static bool read_checked(uint32_t sector,uint8_t *bytes)
{
    uint32_t at,again;
    if (!safe() || nrio_bus_fault || !nrio_lookup_mapped_sector(sector,&at) ||
        at<nrio_nand_data_base || at%512 || at/512>=physical_limit) return false;
    nrio_cached_logical_page=UINT32_MAX;
    return disk->readSectors(sector,1,bytes) && !nrio_bus_fault && !nrio_reads.failed &&
           nrio_lookup_mapped_sector(sector,&again) && again==at && safe();
}
static bool write_checked(uint32_t sector,const uint8_t *data)
{
    if (!writing || !safe() || nrio_bus_fault || nrio_reads.failed || nrio_reads.retries ||
        nrio_reads.corrected || nrio_reads.code_bits ||
        sector<current.start || sector>=current.start+2*current.size) return false;
    return disk->writeSectors(sector,1,data) && !nrio_bus_fault && safe();
}
static void close_volume(void)
{
    if (io.legacy) nrio_legacy_unmount();
    if (disk) nrioTool_close_cart_sectors();
    disk=NULL;
    io=(struct fa_io){0};
}
static bool open_volume(bool writable)
{
    if (!safe() || nrio_cart_probe_is_foreign()) return false;
    struct nrio_fat_check map;
    enum nrio_cart_filesystem fs=nrioTool_check_report_filesystem(&map);
    if (map.read_errors || map.rejected) return false;
    if (fs==NRIO_CART_FS_NO_MAP && !map.markers && !writable) {
        if (!nrio_legacy_mount()) return false;
        io=(struct fa_io){nrio_legacy_sectors(),0,true,nrio_legacy_sector,NULL,progress};
        return true;
    }
    if (fs!=NRIO_CART_FS_READY) return false;
    struct nrio_raw_info info;
    if (!nrio_open_cart_view(NRIO_RAW_MAIN_READ,&info)) return false;
    physical_limit=info.sectors;
    uint32_t id=info.nand_id;
    uint8_t buf[512] __attribute__((aligned(4)));
    // Bind backups to the active physical table as well as the FAT and directory tree.
    for (unsigned i=0;i<128;i++) {
        if (!safe() || !nrio_recovery_read(map.map_address/512+i,1,buf)) {
            nrio_recovery_shutdown();
            return false;
        }
        id=crc32(id,buf,512);
    }
    nrio_recovery_shutdown();
    disk=nrioTool_open_cart_sectors(writable);
    if (!disk || map.map_address!=nrio_block_table_address) { close_volume(); return false; }
    io=(struct fa_io){nrio_sector_capacity,id,false,read_checked,writable?write_checked:NULL,progress};
    return true;
}

static bool make_folder(char folder[48],char last[72])
{
    struct stat st;
    last[0]=0;
    if (mkdir("sd:/nrioFiles",0777) && errno!=EEXIST) return false;
    DIR *dir=opendir("sd:/nrioFiles");
    if (!dir) return false;
    int free_index=0, latest=-1;
    struct dirent *e;
    while ((e=readdir(dir))) {
        const char *name=e->d_name;
        if (strlen(name)!=6 || strncmp(name,"FAT",3) || strspn(name+3,"0123456789")!=3) continue;
        int i=(name[3]-'0')*100+(name[4]-'0')*10+name[5]-'0';
        if (i>=free_index) free_index=i+1;
        if (i<=latest) continue;
        char path[72];
        snprintf(path,sizeof path,"sd:/nrioFiles/FAT%03d/UNDO.BIN",i);
        if (!stat(path,&st)) { latest=i; strcpy(last,path); }
    }
    if (closedir(dir)) return false;
    if (free_index>=1000) return false;
    snprintf(folder,48,"sd:/nrioFiles/FAT%03d",free_index);
    return mkdir(folder,0777)==0;
}

static void repair(const char *folder,const char *prior,bool undo,bool resume)
{
    char path[72],body[224];
    if (undo || resume) snprintf(path,sizeof path,"%s",prior);
    else snprintf(path,sizeof path,"%s/UNDO.BIN",folder);
    uint32_t identity=io.identity;
    struct fa_plan plan;
    if ((!undo && !resume && !fa_backup(&io,&current,path)) ||
        fa_inspect(&io,&current,path,&plan)==FA_UNRELATED ||
        !(undo ? plan.repaired : plan.original) || unreliable()) {
        notice("Backup check failed","No matching backup.\nNo changes to the cart."); return;
    }
    close_volume();
    if (!safe() || !nrio_fat_save_idle()) {
        notice("Check saves first","Cannot verify idle saves.\nUse Guided Setup or back up\nthe cart before repair.\nNo cart changes."); return;
    }
    unsigned changes=undo ? plan.repaired : plan.original;
    snprintf(body,sizeof body,"%s\nFAT sectors\t%u\n%s\n#Verified SD backup\n%.21s\nUNDO.BIN\nKeep power connected.",
             undo?"!Restore previous FAT links?":resume?"!Finish interrupted repair?":"!Fill missing FAT links?",
             changes,undo?"Returns the old differences.":"File contents stay in place.",path);
    OperationPage(false,undo?"Undo FAT repair":"Review FAT repair",body,"L + R + A   Write","B   Cancel");
    if (!nrio_wait_write_keys() || !safe()) return;
    OperationPage(false,"Checking cart again","Leave both cards inserted.\nKeep power connected.","Please wait",NULL);
    writing=true;
    enum fa_result result=FA_CONFLICT;
    if (open_volume(true) && io.identity==identity && fa_scan(&io,&check,NULL,false) &&
        fa_compare(&check,&current) && !nrio_reads.corrected && !nrio_reads.code_bits &&
        !nrio_reads.failed && !nrio_reads.retries)
        result=fa_apply(&io,&check,path,undo,false);
    fa_free(&check);
    close_volume();
    bool verified=false;
    if ((result==FA_DONE || result==FA_REVERTED) && open_volume(false) &&
        !io.legacy && io.identity==identity && fa_scan(&io,&check,NULL,false)) {
        enum fa_state observed=fa_inspect(&io,&check,path,&plan);
        if (result==FA_REVERTED) {
            if (!fa_compare(&current,&check) || unreliable()) result=FA_PARTIAL;
        } else verified=observed==(undo ? FA_ORIGINAL : FA_REPAIRED) && !unreliable();
    } else if (result==FA_REVERTED) result=FA_PARTIAL;
    char receipt[80];
    snprintf(receipt,sizeof receipt,"%s/REPORT.TXT",folder);
    FILE *log=fopen(receipt,"ab");
    if (log) {
        fprintf(log,"Action %s, FAT sectors planned %u, backup %s\n",
                undo?"undo":resume?"resume":"repair",changes,path);
        fprintf(log,"Result %s\n",verified?"verified after reopen":
                result==FA_REVERTED?"rollback verified":
                result==FA_CONFLICT?"stopped before write":"unverified");
        if (check.complete) fprintf(log,"Post-write FAT differences %u\n",check.differ);
        fclose(log);
    }
    if (verified || result==FA_REVERTED) {
        snprintf(body,sizeof body,"FAT differences\nBefore\t%u\nAfter\t%u\n"
                 "Files\t%u\nDirectories\t%u\n#Backup folder\n%.20s",
                 current.differ,check.differ,check.result.files,check.result.dirs,path);
        OperationPage(true,"Filesystem recheck",body,"Keep UNDO.BIN on SD",NULL);
    }
    fa_free(&check);
    close_volume();
    writing=false;
    if (verified) notice(undo?"Undo verified":"Repair verified",
        "Reopened and checked FAT.\nKeep your SD backup.\nPower off and scan again.");
    else if (result==FA_CONFLICT) notice("Repair stopped","Cart, reads or backup changed.\nNo writes started.");
    else if (result==FA_REVERTED) notice("Write failed","Original sectors restored.\nKeep the backup. Recheck.");
    else notice("Verification failed","Writes may be incomplete.\nKeep the SD backup.\nDo not format or launch games.");
}

void nrio_fat_screen(void)
{
    if (!isDSiMode() || !safe()) return;
    const struct nrio_read_stats previous=nrio_reads;
    const bool old_ecc=nrio_browser_ecc;
    nrio_browser_ecc=true;
    TopDebugOverlayBegin();
    bool deep=false;
    for (;;) {
        char folder[48],last[72],path[80],body[256];
        ticks=0;
        nrio_reads=(struct nrio_read_stats){0};
        OperationPage(true,"Filesystem check",deep?"Checking files and metadata.":"Checking FAT and directories.",
                      "Read only",NULL);
        OperationPage(false,"Opening cart","Checking the storage map...","Please wait",NULL);
        if (!make_folder(folder,last)) {
            notice("SD unavailable","Need room for a new report.\nCheck sd:/nrioFiles."); break;
        }
        snprintf(path,sizeof path,"%s/REPORT.TXT",folder);
        FILE *log=fopen(path,"wb");
        if (!log || !open_volume(false)) {
            if (log) { fputs("Cannot open a verified map.\n",log); fclose(log); }
            notice("Cannot read filesystem","Check Cart for map errors.\nDo not format to test a mount."); break;
        }
        fprintf(log,"%s, %s scan, map ID %08lX\n",io.legacy?"Legacy read only":"NRIO",
                deep?"allocated data":"metadata",(unsigned long)io.identity);
        bool ok=fa_scan(&io,&current,log,deep);
        struct fa_plan plan={0};
        enum fa_state prior=FA_UNRELATED;
        if (ok && !io.legacy && !unreliable() && last[0]) {
            prior=fa_inspect(&io,&current,last,&plan);
            if (prior!=FA_UNRELATED)
                fprintf(log,"Backup %s, original sectors %u, repaired sectors %u\n",
                        last,plan.original,plan.repaired);
        }
        fprintf(log,"ECC checked %lu, corrected %lu, code bits %lu, retries %lu, failures %lu\n%s\n",
            (unsigned long)nrio_reads.checked,(unsigned long)nrio_reads.corrected,
            (unsigned long)nrio_reads.code_bits,(unsigned long)nrio_reads.retries,
            (unsigned long)nrio_reads.failed,ok?"Scan complete":current.failure);
        fprintf(log,"Orphan clusters agreed by allocation tables: %u\n",current.recoverable);
        bool saved=!ferror(log);
        if (fclose(log) || !saved) { notice("Report failed","Check SD free space."); break; }
        if (!ok) { notice("Scan stopped",current.failure); break; }
        const struct fa_counts *r=&current.result;
        bool weak=!io.legacy && unreliable();
        bool fix=current.eligible && !weak;
        bool recover=current.recoverable && !current.conflict && !current.errors;
        bool undo=!weak && (prior==FA_REPAIRED || prior==FA_INTERRUPTED);
        bool resume=prior==FA_INTERRUPTED;
        snprintf(body,sizeof body,"FAT%u   %u files   %u dirs\nFAT differences\t%u\nInvalid links\t%u\n"
                 "Loops / shared\t%u / %u\nSizes / entries\t%u / %u\n"
                 "Orphan clusters\t%u\nBad clusters\t%u",
                 current.bits,r->files,r->dirs,current.differ,r->invalid,r->loops,r->shared,
                 r->sizes,r->entries,r->lost,r->bad);
        OperationPage(true,deep?"File data checked":"Filesystem report",body,folder,NULL);
        const char *state=io.legacy?"Legacy volume. Read only.":
            weak?"ECC issues. Back up first.":current.clipped?"FAT bounds limited. Read only.":
            resume?"Partial FAT repair found.":prior==FA_REPAIRED?"Previous repair matches.":
            fix?"Missing FAT links found.":current.proposed?"PC rebuild. See report.":
            current.conflict?"Conflicting links. Read only.":
            current.errors || r->lost || r->bad?"Issues found. See report.":"No structural errors found.";
        snprintf(body,sizeof body,"%s\n%s\n%s%s%s%sKeep REPORT.TXT on SD.",state,
            io.legacy?"Repeated reads. No ECC scan.":"Map checked on each read.",
            !deep?"A   Scan file data too\n":"",fix?(resume?"X   Review resume\n":"X   Review FAT repair\n"):"",
            recover?"Y   Recover orphans to SD\n":"",undo?"R   Review undo\n":"");
        OperationPage(false,"Check filesystem",body,"B   Back",NULL);
        unsigned k=wait_key(KEY_B|(!deep?KEY_A:0)|(fix?KEY_X:0)|(recover?KEY_Y:0)|(undo?KEY_R:0));
        if (k&KEY_B) break;
        if (k&KEY_A) { deep=true; fa_free(&current); close_volume(); continue; }
        if (k&KEY_Y) {
            if (!fa_scan(&io,&check,NULL,false) || !fa_compare(&current,&check)) {
                notice("Export stopped","Cannot recheck the directory.\nNo cart changes.");
                fa_free(&check);
                break;
            }
            fa_free(&check);
            unsigned files=0;
            ok=fa_recover(&io,&current,folder,&files);
            snprintf(body,sizeof body,"%u fragments saved on SD.\n%s\nCheck .CHK files on PC.\nOriginal names and sizes\nmay be unavailable.",files,folder);
            notice(ok?"Recovery finished":"Recovery stopped",body);
        } else repair(folder,last,(k&KEY_R)!=0,resume);
        break;
    }
    close_volume();
    fa_free(&current);
    nrio_browser_ecc=old_ecc;
    nrio_reads=previous;
    WorkspaceEnd();
    TopDebugOverlayEnd();
}
