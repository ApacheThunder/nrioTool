#include <nds.h>
#include <fcntl.h>
#include <unistd.h>
#include "../nrio-driver/ftl/read-stats.h"
#include "cart/slot1-watch.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "xulu-file-restore.h"

static const char *editSettings() {
    using namespace browser;
    // Constant initialization avoids a first-use guard that calls unsupported
    // pthread_cond_broadcast on the DS runtime before the INI can load.
    static XuluConfig config{};
    if (!config.load()) return "Check XULU.INI or XULU.CBK.";
    const char *labels[Options]={"Volume","Animations","Clock","Touch","Start at",
                                 "Startup sound","Launch log","Save details","Auto XMenu"};
    const char *levels[]={"Muted","25%","50%","75%","100%"};
    int row=AutoXMenu;
    for (;;) {
        consoleClear();
        puts("XuluMenu   /   N-Card settings\n");
        for (int i=0;i<Options;++i) {
            int v=config.prefs.value[i];
            const char *value=v?"On":"Off";
            if (i==Volume) value=levels[v];
            if (i==Twelve) value=v?"12 hour":"24 hour";
            if (i==Resume) value=v?"Last title":"Root";
            printf("%c %-16s %s\n",i==row?'>':' ',labels[i],value);
        }
        puts("\nDS uDisk replacement only\nboot.nds > udisk.nds >\nautorun1, 2, 3 >");
        puts(config.prefs.value[AutoXMenu]?"xmenu.dat if present":"XuluMenu browser");
        puts("Hold B at boot for browser.\n\nD-pad Left/Right  Change\nSTART Save   B Cancel");
        int k;
        do {
            swiWaitForVBlank();
            if (!nrio_slot1_allowed()) return nullptr;
            scanKeys();
            k=keysDown()&(KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT|KEY_A|KEY_START|KEY_B);
        } while (!k);
        if (k&KEY_B) return nullptr;
        if (k&KEY_START) {
            consoleClear();
            puts("Saving XULU.INI...");
            const char *error=config.save();
            return error?error:"N-Card settings verified.";
        }
        if (k&KEY_UP) row=(row+Options-1)%Options;
        else if (k&KEY_DOWN) row=(row+1)%Options;
        else {
            int &v=config.prefs.value[row];
            int count=row==Volume?5:2;
            v=(v+((k&KEY_LEFT)?count-1:1))%count;
        }
    }
}

void RunXuluSettings() {
    SelectBotConsole();
    consoleClear();
    puts("Checking N-Card...");
    const char *message="Cannot mount N-Card.";
    if (nrioTool_check_cart_filesystem()==NRIO_CART_FS_READY && nrioTool_mount_setup_cart()) {
        message=editSettings();
        nrioTool_unmount_setup_cart();
    }
    if (message && nrio_slot1_allowed()) {
        consoleClear();
        puts(message);
        puts("\nA or B Back");
        do { swiWaitForVBlank(); scanKeys(); }
        while (nrio_slot1_allowed() && !(keysDown()&(KEY_A|KEY_B)));
    }
}


void InstallXuluMenu() {
    SelectBotConsole();
    consoleClear();
    puts("Install XuluMenu (file)\nKeep power connected.\nChecking N-Card...");
    nrio_xulu_manifest manifest;
    const char *message="Cannot read bundled menu.";
    if (nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST,&manifest,sizeof(manifest)) &&
        manifest.menu_bytes>=0x4000 && manifest.menu_bytes<=filemenu::limit) {
        message="Cannot mount N-Card.";
        if (nrioTool_check_cart_filesystem()==NRIO_CART_FS_READY && nrioTool_mount_setup_cart()) {
            message=filemenu::install({manifest.menu_bytes,manifest.menu_crc});
            nrioTool_unmount_setup_cart();
        }
    }
    if (!nrio_slot1_allowed()) return;
    puts(message);
    puts("uDisk unchanged.\n\nA or B Back");
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && !(keysDown()&(KEY_A|KEY_B)));
}


// Separate report action. The installer's early return for identical files
// must remain free of backup, setting and override changes.
void XuluStatus() {
    SelectBotConsole();
    consoleClear();
    puts("Reading menu files...");
    nrio_xulu_manifest manifest{};
    if (!nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST,&manifest,sizeof(manifest)) ||
        !filemenu::xulu(filemenu::source,manifest.menu_bytes) ||
        !nrio_file_matches(filemenu::source,{manifest.menu_bytes,manifest.menu_crc})) {
        puts("Cannot verify bundled menu.");
    } else if (nrioTool_check_cart_filesystem()!=NRIO_CART_FS_READY || !nrioTool_mount_report_cart()) {
        puts("Cannot mount N-Card.");
    } else {
        static XuluConfig config{};
        nrio_file_id installed{};
        const char *status=filemenu::menuStatus({manifest.menu_bytes,manifest.menu_crc},installed);
        const char *automatic=!config.load() ? "unknown" :
            config.prefs.value[browser::AutoXMenu] ? "on" : "off";
        consoleClear();
        puts("XuluMenu status / read only");
        printf("\nVersion and CRC32\nBundle  %-7s %08lX\n",
               filemenu::versionLabel({manifest.menu_bytes,manifest.menu_crc}),(unsigned long)manifest.menu_crc);
        if (installed.bytes) printf("Cart    %-7s %08lX\n",filemenu::versionLabel(installed),(unsigned long)installed.crc);
        puts(status);
        int backup=filemenu::present(filemenu::backup);
        printf("Stock backup  %s\n",!backup ? "absent" :
               backup>0 && filemenu::stock(filemenu::backup) ? "resources OK" : "check failed");
        printf("\nFirst file by boot route\nStock     %s\nXulu      %s\nAuto XMenu    %s\n",
               filemenu::firstBootFile(true),filemenu::firstBootFile(false),automatic);
        puts("\nLast File Browser session");
        if (!nrio_reads.checked) puts("No checked NRIO reads yet.");
        else printf("Checked    %lu sectors\nCorrected  %lu data\nECC bits   %lu\nRereads    %lu\nFailed     %lu checks\n",
                    (unsigned long)nrio_reads.checked,(unsigned long)nrio_reads.corrected,
                    (unsigned long)nrio_reads.code_bits,(unsigned long)nrio_reads.retries,
                    (unsigned long)nrio_reads.failed);
        nrioTool_unmount_setup_cart();
    }
    if (!nrio_slot1_allowed()) return;
    puts("\nA or B Back");
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && !(keysDown()&(KEY_A|KEY_B)));
}

static bool approveStockRestore(const filemenu::RestorePlan &plan) {
    consoleClear();
    puts("Restore stock XMenu (file)\n");
    printf("Source   %s\n",plan.from);
    printf("Stock    %08lX\n",(unsigned long)plan.stockId.crc);
    printf("XuluMenu %08lX\n",(unsigned long)plan.menuId.crc);
    printf("Rollback on SD\n%s\n",plan.rollback);
    printf("\nFirst file by boot route\nStock   %s\nXulu    %s\n",
           filemenu::firstBootFile(true),filemenu::firstBootFile(false));
    if (plan.finishOnly) {
        puts("\nStock XMenu is installed.\nVerify both rollback copies\nand remove cart:/XULU.RBK?");
        puts("SD copy stays.\n\nA Finish    B Cancel");
    } else {
        puts(plan.resume ? "\nResume interrupted restore?" : "\nReplace cart:/xmenu.dat?");
        puts("uDisk and saves unchanged.\nKeep power connected.\n\nA Restore    B Cancel");
    }
    // Consume the picker key. A held during entry must not confirm.
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && (keysHeld() & (KEY_A|KEY_B)));
    while (nrio_slot1_allowed()) {
        swiWaitForVBlank();
        scanKeys();
        const unsigned keys=keysDown();
        if (keys&KEY_B) return false;
        if (keys&KEY_A) return true;
    }
    return false;
}

static const char *restoreWithReview() {
    using namespace filemenu;
    RestorePlan plan{};
    if (nrioTool_check_cart_filesystem()!=NRIO_CART_FS_READY || !nrioTool_mount_report_cart())
        return "Cannot read N-Card.";
    const char *message=reviewRestore(plan);
    bool confirmed=!message && nrio_slot1_allowed() && approveStockRestore(plan);
    nrioTool_unmount_setup_cart();
    if (!confirmed) return message;
    consoleClear();
    puts("Rechecking files...");
    if (!nrio_slot1_allowed() || !nrioTool_mount_setup_cart()) return "Cannot reopen N-Card.";
    message=restoreStock(plan);
    nrioTool_unmount_setup_cart();
    if (message) return message;
    puts("Checking installed menu...");
    if (!nrio_slot1_allowed() || !nrioTool_mount_setup_cart()) return "Reopen failed. Keep XULU.RBK.";
    message=finishRestore(plan);
    nrioTool_unmount_setup_cart();
    printf("Rollback copy on SD\n%s\n",plan.rollback);
    return message;
}

void RestoreStockMenu() {
    SelectBotConsole();
    consoleClear();
    puts("Stock XMenu / read only\nVerifying menu and backups...");
    const struct nrio_read_stats stats=nrio_reads;
    bool old=nrio_browser_ecc;
    nrio_browser_ecc=true;
    const char *message=restoreWithReview();
    nrio_browser_ecc=old;
    nrio_reads=stats;
    if (!nrio_slot1_allowed() || !message) return;
    puts(message);
    puts("\nA or B Back");
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && !(keysDown() & (KEY_A|KEY_B)));
}

extern "C" const char *nrio_check_banks(void);

static const char *backupState(const char *path, nrio_file_id stock) {
    int found = filemenu::present(path);
    if (!found) return "absent";
    if (found < 0 || !stock.bytes) return "unknown";
    return nrio_file_matches(path, stock) ? "verified" : "mismatch";
}

static bool saveChecks(char *path, size_t capacity, const char *report, size_t bytes) {
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(path, capacity, "sd:/QA%03u.TXT", i);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return false;
        }
        bool ok = write(fd, report, bytes) == (ssize_t)bytes;
        if (close(fd) || !ok) return false;
        return nrio_file_matches(path, {bytes, nrio_update_crc32(UINT32_MAX, (const uint8_t *)report, bytes) ^ UINT32_MAX});
    }
    return false;
}

bool XuluDiskSaveIdle() {
    if (nrioTool_check_cart_filesystem()!=NRIO_CART_FS_READY || !nrioTool_mount_report_cart())
        return false;
    bool idle=filemenu::saveIdle();
    nrioTool_unmount_setup_cart();
    return idle && nrio_slot1_allowed();
}

void RunCartChecks() {
    SelectBotConsole();
    consoleClear();
    puts("Checking bundle...");
    static char report[1024];
    static XuluConfig config{};
    nrio_xulu_manifest m{};
    nrio_file_id installed{}, stock{};
    bool bundle = nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST, &m, sizeof(m)) &&
        filemenu::xulu(filemenu::source, m.menu_bytes) &&
        nrio_file_matches(filemenu::source, {m.menu_bytes, m.menu_crc});
    auto previous = nrio_reads;
    bool oldECC = nrio_browser_ecc;
    nrio_browser_ecc = true;
    nrio_reads = {};
    if (nrioTool_check_cart_filesystem() == NRIO_CART_FS_READY && nrioTool_mount_report_cart()) {
        puts("Checking menu and backups...");
        const char *menu = filemenu::menuStatus({m.menu_bytes, m.menu_crc}, installed);
        const char *automatic = !config.load() ? "unknown" :
            config.prefs.value[browser::AutoXMenu] ? "on" : "off";
        const char *stockBoot = filemenu::firstBootFile(true);
        const char *xuluBoot = filemenu::firstBootFile(false);
        if (!nrio_asset_info(NRIO_ASSET_XMENU, &stock.bytes, &stock.crc)) stock = {};
        const char *cartBak = backupState(filemenu::backup, stock);
        const char *sdBak = backupState(filemenu::sdBackup, stock);
        const char *journal = filemenu::saveIdle() ? "idle" : "pending or unreadable";
        filemenu::RestorePlan plan{};
        const char *reason = filemenu::reviewRestore(plan);
        puts("Checking banks and ECC...");
        const char *banks = nrio_slot1_allowed() ? nrio_check_banks() : "Cart removed.";
        nrioTool_unmount_setup_cart();
        consoleClear();
        int len = snprintf(report, sizeof report,
            "N-Card checks / read only\nBundle %s %08lX %s\nCart   %s %08lX\n%s\n"
            "Stock boot %s\nXulu boot  %s\nAuto XMenu %s\n"
            "Cart backup %s\nSD backup   %s\nSave %s\nStock restore review\n%s\n%s\n"
            "Sectors %lu  corrected %lu\nECC bits %lu  retries %lu\nFailed reads %lu\n",
            bundle ? filemenu::versionLabel({m.menu_bytes,m.menu_crc}) : "-",
            (unsigned long)m.menu_crc, bundle ? "OK" : "FAILED", filemenu::versionLabel(installed),
            (unsigned long)installed.crc, bundle ? menu : "Comparison unavailable",
            stockBoot, xuluBoot, automatic, cartBak, sdBak, journal,
            reason ? reason : plan.finishOnly ? "Ready to finish" : plan.resume ? "Ready to resume" : "Ready", banks,
            (unsigned long)nrio_reads.checked, (unsigned long)nrio_reads.corrected,
            (unsigned long)nrio_reads.code_bits, (unsigned long)nrio_reads.retries,
            (unsigned long)nrio_reads.failed);
        char path[24];
        puts(report);
        puts(len > 0 && (size_t)len < sizeof report && saveChecks(path, sizeof path, report, len)
             ? path : "SD report not verified.");
    } else {
        puts("Cannot mount N-Card.");
    }
    nrio_reads = previous;
    nrio_browser_ecc = oldECC;
    puts("A or B Back");
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && !(keysDown() & (KEY_A | KEY_B)));
}

#include "file-browser/b7-review.h"
#include <new>

static bool b7Poll() {
    scanKeys();
    return nrio_slot1_allowed() && !nrio_reads.failed && !(keysHeld()&KEY_B);
}

static int b7Input() {
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && (keysHeld()&(KEY_A|KEY_B|KEY_X)));
    while (nrio_slot1_allowed()) {
        swiWaitForVBlank();
        scanKeys();
        int pressed=keysDown() | (keysDownRepeat()&(KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT));
        if (pressed) return pressed;
    }
    return KEY_B;
}

static bool inspectB7(b7review::Review &list,const b7review::Entry *selected) {
    consoleClear();
    puts(selected ? "Rechecking library..." : "Scanning B7 files (read only)");
    puts("B  Stop");
    if (!nrio_slot1_allowed() || nrioTool_check_cart_filesystem()!=NRIO_CART_FS_READY)
        return false;
    bool writeCart=selected && selected->card();
    if (!(writeCart ? nrioTool_mount_setup_cart() : nrioTool_mount_report_cart())) return false;
    bool ok=list.scan(b7Poll) && b7Poll();
    if (ok && selected) ok=(!writeCart || filemenu::saveIdle()) && list.park(*selected);
    nrioTool_unmount_setup_cart();
    return ok;
}

static void reviewB7List() {
    using namespace b7review;
    auto *list=new(std::nothrow) Review;
    if (!list || !inspectB7(*list,nullptr)) {
        delete list;
        puts("Scan stopped or incomplete.\nNo files changed.\nA/B Back");
        b7Input();
        return;
    }
    unsigned candidates=0, orphans=0;
    for (unsigned i=0;i<list->count;i++) {
        candidates+=list->entries[i].eligible();
        orphans+=list->entries[i].state==Orphan;
    }
    unsigned index=0, offset=0;
    while (nrio_slot1_allowed()) {
        consoleClear();
        printf("B7 review   %u games\n%u stale  %u orphan repairs\n\n",list->games,candidates,orphans);
        if (!list->count) { puts("No B7 files found.\nA/B Back"); b7Input(); break; }
        const Entry &e=list->entries[index];
        static const char *labels[]={
            "Repair beside game. Keep.",
            "No sibling game. Review only.",
            "FX2 without FIX. Keep.",
            "Unknown format. Keep.",
            "Matching game. Keep.",
            "No match. May be another cart.",
            "ROM size or cluster changed.",
            "Game missing from cart."
        };
        printf("File %u/%u   %lu bytes\n",index+1,list->count,(unsigned long)e.bytes);
        printf("%.120s\n",e.path+offset);
        puts(labels[e.state]);
        puts("\nD-pad Up/Down  File");
        if (strlen(e.path)>120) puts("D-pad Left/Right  Path");
        if (e.eligible()) puts("X  Review cache rename");
        puts("B  Back");
        int key=b7Input();
        if (key&KEY_B) break;
        if (key&(KEY_UP|KEY_DOWN)) {
            index=(index+((key&KEY_UP)?list->count-1:1))%list->count;
            offset=0;
        } else if ((key&KEY_RIGHT) && offset+120<strlen(e.path)) offset+=120;
        else if ((key&KEY_LEFT) && offset) offset-=120;
        else if (key==KEY_X && e.eligible()) {
            consoleClear();
            puts("Park one stale cache?");
            printf("%s  %s\n",e.card()?"Cart":"SD",strrchr(e.path,'/')+1);
            puts("Rename .B74 to .B7K.\nNo space reclaimed.\nNext check may take longer.\n\nA  Confirm    B  Cancel");
            if (b7Input()!=KEY_A) continue;
            auto *again=new(std::nothrow) Review;
            bool ok=again && inspectB7(*again,&e);
            delete again;
            puts(ok?"Cache parked and verified.":"Stopped. Check .B74 and .B7K.");
            puts("A/B Back");
            b7Input();
            break;
        }
    }
    delete list;
}

void ReviewB7() {
    SelectBotConsole();
    auto previous=nrio_reads;
    bool old=nrio_browser_ecc;
    nrio_browser_ecc=true;
    nrio_reads={};
    reviewB7List();
    nrio_reads=previous;
    nrio_browser_ecc=old;
}
