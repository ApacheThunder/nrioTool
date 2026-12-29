#include <nds.h>
#include <fcntl.h>
#include <unistd.h>
#include "../nrio-driver/ftl/read-stats.h"
#include "../nrio-driver/ftl/state.h"
#include "cart/slot1-watch.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "ui/picker.h"
#include "ui/layout-help.h"
#include "xulu-file-restore.h"
#include "diagnostics/journal-status.h"
#include "diagnostics/library-report.h"
#include <new>

static const char *editSettings() {
    using namespace browser;
    // Constant initialization avoids a first-use guard that calls unsupported
    // pthread_cond_broadcast on the DS runtime before the INI can load.
    static XuluConfig config{};
    if (!config.load()) return "Check XULU.INI or XULU.CBK.";
    const char *labels[Options]={"Volume","Animations","Clock","Touch","Start at",
                                 "Startup sound","Launch log","Save details","Auto XMenu","Verbose boot","Check game data","Separate saves"};
    const char *levels[]={"Muted","25%","50%","75%","100%"};
    int row=AutoXMenu;
    for (;;) {
        char body[256];
        unsigned first=row>6?row-6:0;
        size_t used=0;
        for (int i=first;i<int(first)+7 && i<Options;++i) {
            int v=config.prefs.value[i];
            const char *value=v?"On":"Off";
            if (i==Volume) value=levels[v];
            if (i==Twelve) value=v?"12 hour":"24 hour";
            if (i==Resume) value=v?"Last title":"Root";
            used+=snprintf(body+used,sizeof body-used,i==row?"!%s    %s\n":"%s\t%s\n",labels[i],value);
        }
        if (row==SeparateDSiSaves)
            OperationPage(true,"Separate saves","Off shares Game.SAV for DS\nand DSi enhanced games.\nOn uses Game.dsi.SAV for DSi.\nIf files differ, choose which\nto keep at the next shared\nlaunch. Both are backed up.",
                          "D-pad Up/Down    Select",nullptr);
        else if (row==CheckGameData)
            OperationPage(true,"Check game data","On checks banked games and\nuses verified cache records.\nOff skips the full scan and\ncan miss damaged data.\nHold L at launch to check once.",
                          "D-pad Up/Down    Select",nullptr);
        else OperationPage(true,"N-Card startup",
            config.prefs.value[AutoXMenu] ?
            "#Boot order\nboot.nds > udisk.nds\nautorun1, 2, 3 > xmenu.dat\nHold B for the browser." :
            "#Boot order\nboot.nds > udisk.nds\nautorun1, 2, 3 > browser\nHold B for the browser.",
            "D-pad Up/Down    Select",nullptr);
        OperationPage(false,"XuluMenu settings",body,"Left/Right Edit   START Save   B Back",nullptr);
        int k;
        do {
            swiWaitForVBlank();
            if (!nrio_slot1_allowed()) return nullptr;
            scanKeys();
            k=keysDown()&(KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT|KEY_A|KEY_START|KEY_B);
        } while (!k);
        if (k&KEY_B) return nullptr;
        if (k&KEY_START) {
            OperationPage(false,"XuluMenu settings","Saving XULU.INI...","Please wait",nullptr);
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
    TopDebugOverlayBegin();
    OperationPage(false,"XuluMenu settings","Checking N-Card...","Please wait",nullptr);
    const char *message="Cannot open cart files.\nRun Check Cart. Do not format.\nNo menu changes.";
    const auto fs=nrioTool_check_cart_filesystem();
    if (fs==NRIO_CART_FS_NO_MAP) message=NRIO_MENU_NO_MAP;
    if (fs==NRIO_CART_FS_READY && nrioTool_mount_setup_cart()) {
        message=editSettings();
        nrioTool_unmount_setup_cart();
    }
    if (message && nrio_slot1_allowed()) {
        OperationPage(false,"XuluMenu settings",message,"A or B Back",nullptr);
        do { swiWaitForVBlank(); scanKeys(); }
        while (nrio_slot1_allowed() && !(keysDown()&(KEY_A|KEY_B)));
    }
    WorkspaceEnd();
    TopDebugOverlayEnd();
}


namespace {
// File operations are synchronous. Keep text buffers off the ARM9 stack.
static char stepText[384], pageText[384];
static const char *operationTitle;
struct FileScreen {
    explicit FileScreen(const char *title) {
        operationTitle=title;
        stepText[0]=0;
        TopDebugOverlayBegin();
    }
    ~FileScreen() { WorkspaceEnd(); TopDebugOverlayEnd(); }
};

static void fileResult(const char *message) {
    if (!message || !nrio_slot1_allowed()) return;
    OperationPage(false,operationTitle,message,"A / B   Back",nullptr);
    do { swiWaitForVBlank(); scanKeys(); }
    while (nrio_slot1_allowed() && !(keysDown()&(KEY_A|KEY_B)));
}
}

void filemenu::showStep(const char *message) {
    // Retain the last five steps, including any higher-priority override.
    unsigned lines=0;
    for (const char *p=stepText;*p;++p) if (*p=='\n') ++lines;
    if (lines>=5) {
        const char *next=strchr(stepText,'\n')+1;
        memmove(stepText,next,strlen(next)+1);
    }
    size_t used=strlen(stepText);
    snprintf(stepText+used,sizeof stepText-used,"%s\n",message);
    OperationPage(false,operationTitle,stepText,"Keep power connected",nullptr);
}

bool InstallXuluMenu() {
    bool verified=false;
    FileScreen screen("Install XuluMenu");
    OperationPage(true,"File installation","#Target\ncart:/xmenu.dat\n#Stock backup\n"
                  "cart:/DSYSTEM/XMENU.BAK\n#SD backup\nsd:/nrioFiles/",
                  "uDisk and game saves stay in place",nullptr);
    filemenu::showStep("Checking N-Card...");
    nrio_xulu_manifest manifest;
    const char *message="Cannot read bundled menu.\nCopy nrioTool.nds to the SD\nroot again and relaunch.";
    if (nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST,&manifest,sizeof(manifest)) &&
        manifest.menu_bytes>=0x4000 && manifest.menu_bytes<=filemenu::limit) {
        message="Cannot open cart files.\nRun Check Cart. Do not format.\nNo menu changes.";
        const auto fs=nrioTool_check_cart_filesystem();
        if (fs==NRIO_CART_FS_NO_MAP) message=NRIO_MENU_NO_MAP;
        if (fs==NRIO_CART_FS_READY && nrioTool_mount_setup_cart()) {
            message=filemenu::install({manifest.menu_bytes,manifest.menu_crc},&verified);
            nrioTool_unmount_setup_cart();
        }
    }
    OperationPage(true,"Installation steps",stepText,"uDisk and saves unchanged",nullptr);
    fileResult(message);
    return verified;
}

// The status action never changes the mounted files or boot priority.
void XuluStatus() {
    FileScreen screen("XuluMenu status");
    filemenu::showStep("Reading menu files...");
    nrio_xulu_manifest manifest{};
    if (!nrio_asset_expand(NRIO_ASSET_XULU_MANIFEST,&manifest,sizeof(manifest)) ||
        !filemenu::xulu(filemenu::source,manifest.menu_bytes) ||
        !nrio_file_matches(filemenu::source,{manifest.menu_bytes,manifest.menu_crc})) {
        fileResult("Cannot verify bundled menu.");
        return;
    }
    const auto fs=nrioTool_check_cart_filesystem();
    if (fs!=NRIO_CART_FS_READY || !nrioTool_mount_report_cart()) {
        fileResult(fs==NRIO_CART_FS_NO_MAP ? NRIO_MENU_NO_MAP : "Cannot mount N-Card.");
        return;
    }
    static XuluConfig config{};
    nrio_file_id installed{};
    const char *status=filemenu::menuStatus({manifest.menu_bytes,manifest.menu_crc},installed);
    const char *automatic=!config.load() ? "Unknown" :
        config.prefs.value[browser::AutoXMenu] ? "On" : "Off";
    int backup=filemenu::present(filemenu::backup);
    const char *backupState=!backup?"Absent":
        backup>0 && filemenu::stock(filemenu::backup)?"Resources OK":"Check failed";
    char cart[32]="Unavailable";
    if (installed.bytes) snprintf(cart,sizeof cart,"%s  %08lX",filemenu::versionLabel(installed),
                                  (unsigned long)installed.crc);
    snprintf(pageText,sizeof pageText,
             "Bundle\t%s  %08lX\nCart\t%s\nStock backup\t%s\n"
             "Stock boot\t%s\nXulu boot\t%s\nAuto XMenu\t%s",
             filemenu::versionLabel({manifest.menu_bytes,manifest.menu_crc}),(unsigned long)manifest.menu_crc,
             cart,backupState,filemenu::firstBootFile(true),filemenu::firstBootFile(false),automatic);
    nrioTool_unmount_setup_cart();
    if (!nrio_slot1_allowed()) return;
    OperationPage(true,"Menu versions and CRC32",pageText,"Read only",nullptr);
    if (!nrio_reads.checked)
        snprintf(pageText,sizeof pageText,"%s\n#File browser\nNo checked reads yet.",status);
    else snprintf(pageText,sizeof pageText,
                  "%s\n#Last file browser session\nSectors\t%lu\nCorrected\t%lu\n"
                  "ECC bits\t%lu\nRereads\t%lu\nFailed checks\t%lu",status,
                  (unsigned long)nrio_reads.checked,(unsigned long)nrio_reads.corrected,
                  (unsigned long)nrio_reads.code_bits,(unsigned long)nrio_reads.retries,
                  (unsigned long)nrio_reads.failed);
    fileResult(pageText);
}

static bool approveStockRestore(const filemenu::RestorePlan &plan) {
    snprintf(pageText,sizeof pageText,
             "#Stock source\n%s\nStock CRC32\t%08lX\nXuluMenu CRC32\t%08lX\n"
             "#SD rollback file\n%s",plan.from,(unsigned long)plan.stockId.crc,
             (unsigned long)plan.menuId.crc,plan.rollback);
    OperationPage(true,"Restore stock XMenu",pageText,"Read-only review",nullptr);
    const char *question=plan.finishOnly?
        "!Remove cart:/XULU.RBK?\nStock is installed. Keep SD copy.":
        plan.resume?"!Resume interrupted restore?\nPublish stock cart:/xmenu.dat.":
                    "!Replace cart:/xmenu.dat?\nRestore the verified stock menu.";
    snprintf(pageText,sizeof pageText,"%s\nStock boot\t%s\nXulu boot\t%s\n"
             "uDisk and saves unchanged.\nKeep power connected.",question,
             filemenu::firstBootFile(true),filemenu::firstBootFile(false));
    OperationPage(false,plan.finishOnly?"Finish restore":"Confirm restore",pageText,
                  plan.finishOnly?"A   Finish":plan.resume?"A   Resume":"A   Restore","B   Cancel");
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
    const auto fs=nrioTool_check_cart_filesystem();
    if (fs==NRIO_CART_FS_NO_MAP) return NRIO_MENU_NO_MAP;
    if (fs!=NRIO_CART_FS_READY || !nrioTool_mount_report_cart())
        return "Cannot read N-Card.";
    const char *message=reviewRestore(plan);
    bool confirmed=!message && nrio_slot1_allowed() && approveStockRestore(plan);
    nrioTool_unmount_setup_cart();
    if (!confirmed) return message;
    snprintf(pageText,sizeof pageText,"#Target\ncart:/xmenu.dat\n#SD rollback file\n%s",plan.rollback);
    OperationPage(true,"Stock XMenu",pageText,"uDisk and saves unchanged",nullptr);
    filemenu::showStep("Rechecking files...");
    if (!nrio_slot1_allowed() || !nrioTool_mount_setup_cart()) return "Cannot reopen N-Card.";
    message=restoreStock(plan);
    nrioTool_unmount_setup_cart();
    if (message) return message;
    filemenu::showStep("Checking installed menu...");
    if (!nrio_slot1_allowed() || !nrioTool_mount_setup_cart()) return "Reopen failed. Keep XULU.RBK.";
    message=finishRestore(plan);
    nrioTool_unmount_setup_cart();

    return message;
}

void RestoreStockMenu() {
    FileScreen screen("Restore stock XMenu");
    OperationPage(true,"File restore","#Target\ncart:/xmenu.dat\n#Scope\nMenu file only",
                  "uDisk and saves unchanged",nullptr);
    filemenu::showStep("Checking menu and backups...");
    const struct nrio_read_stats stats=nrio_reads;
    bool old=nrio_browser_ecc;
    nrio_browser_ecc=true;
    const char *message=restoreWithReview();
    nrio_browser_ecc=old;
    nrio_reads=stats;
    fileResult(message);
}

extern "C" const char *nrio_check_banks(char *details, size_t capacity);

static const char *backupState(const char *path, nrio_file_id stock) {
    int found = filemenu::present(path);
    if (!found) return "absent";
    if (found < 0 || !stock.bytes) return "unknown";
    nrio_file_id actual{};
    return filemenu::identifyStock(path, stock, actual) ? "verified" : "mismatch";
}

enum class Receipt { Checks, Library, Incomplete };
static bool saveChecks(char *path, size_t capacity, const char *report, size_t bytes,
                       Receipt kind=Receipt::Checks) {
    const char *format=kind==Receipt::Checks ? "sd:/QA%03u.TXT" :
                       kind==Receipt::Library ? "sd:/LIB%03u.CSV" : "sd:/LIB%03u.ERR";
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(path, capacity, format, i);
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

DiskSave CheckDiskSave() {
    auto fs = nrioTool_check_cart_filesystem();
    if (fs == NRIO_CART_FS_NO_MAP) return DiskSave::NoMap;
    if (fs != NRIO_CART_FS_READY || !nrioTool_mount_report_cart())
        return DiskSave::MountError;
    char owner[XULU_SAVE_PATH_BYTES];
    DiskSave state=filemenu::journalState(owner);
    // Keep the independent idle guard. A second successful read must never
    // turn an inconclusive first read into permission to write firmware.
    if (state==DiskSave::Idle && !filemenu::saveIdle()) state=DiskSave::ReadError;
    if (nrio_bus_fault) state=DiskSave::ReadError;
    nrioTool_unmount_setup_cart();
    return nrio_slot1_allowed() ? state : DiskSave::ReadError;
}

static bool libraryCancelled;
static bool libraryPoll() {
    if (!nrio_slot1_allowed() || nrio_reads.failed || nrio_bus_fault) return false;
    scanKeys();
    libraryCancelled=(keysDown()&KEY_B)!=0;
    return !libraryCancelled;
}

static void libraryReport() {
    OperationPage(true,"Library report","Checking ROMs and DSi data...\nChecking save settings...\nNo file names or save data.","B Cancel",nullptr);
    OperationPage(false,"Library report","Saving game IDs and revisions\nto a new SD report.\nNo changes to the N-Card.","B Cancel",nullptr);
    auto *report=new(std::nothrow) library::Report;
    if (!report) { fileResult("Not enough memory."); return; }
    const auto previous=nrio_reads;
    const bool oldECC=nrio_browser_ecc;
    nrio_browser_ecc=true;
    nrio_reads={};
    libraryCancelled=false;
    bool ok=false;
    if (!nrio_slot1_allowed()) report->stop("Cart unavailable");
    else if (nrioTool_check_cart_filesystem()!=NRIO_CART_FS_READY) report->stop("Check cart filesystem");
    else if (!nrioTool_mount_report_cart()) report->stop("Mount read-only cart");
    else {
        ok=report->scan(libraryPoll);
        if (nrio_bus_fault && !nrio_reads.failed) ok=report->stop("Cart bus fault");
        nrioTool_unmount_setup_cart();
    }
    const auto stats=nrio_reads;
    nrio_reads=previous;
    nrio_browser_ecc=oldECC;
    char path[24];
    if (!nrio_slot1_allowed()) {
        delete report;
        return;
    }
    if (libraryCancelled) strcpy(pageText,"Cancelled with B.\nNo report saved.");
    else if (!ok || stats.failed) {
        const char *why=report->problem ? report->problem : "Scan stopped";
        if (stats.failed && !strcmp(why,"Scan stopped")) why="N-Card read failed";
        // The ERR file is deliberately not accepted as a complete CSV.
        int n=snprintf(report->text+report->used,sizeof report->text-report->used,
                       "# Incomplete: %s, errno=%d, games=%u, skipped=%u, sectors=%lu, retries=%lu, failed=%lu, unreadable=%u, recovered=%u, first_cluster=%lu\n",
                       why,report->error,report->games,report->skipped,(unsigned long)stats.checked,
                       (unsigned long)stats.retries,(unsigned long)stats.failed,
                       report->unreadable,report->recovered,(unsigned long)report->firstCluster);
        bool saved=n>0 && (size_t)n<sizeof report->text-report->used &&
                   saveChecks(path,sizeof path,report->text,report->used+n,Receipt::Incomplete);
        snprintf(pageText,sizeof pageText,"!Library scan incomplete\n%s\nError code\t%d\nRetail headers\t%u\nUnreadable files\t%u\n%s",
                 why,report->error,report->games,report->unreadable,
                 saved?path:"SD log not verified");
    }
    else if (!saveChecks(path,sizeof path,report->text,report->used,Receipt::Library))
        strcpy(pageText,"!SD report not verified.");
    else snprintf(pageText,sizeof pageText,"Report verified\n%s\nRetail headers\t%u\nIncomplete DSi\t%u\nSave conflicts\t%u",
                  path,report->games,report->incomplete,report->conflicts);
    OperationPage(true,"Library report",pageText,"No N-Card changes",nullptr);
    char detail[144]="Return to check results.";
    if (!libraryCancelled && !ok && report->firstLeaf[0])
        snprintf(detail,sizeof detail,"#First read error\n%s\nCluster\t%lu\nNo N-Card changes.",
                 report->firstLeaf,(unsigned long)report->firstCluster);
    delete report;
    fileResult(detail);
}

void RunCartChecks() {
    FileScreen screen("N-Card checks");
    OperationPage(true,"Read-only diagnostics","Checking menu, saves and banks.\n"
                  "The report is saved to the SD.","No changes to the N-Card",nullptr);
    filemenu::showStep("Checking bundle...");
    static char report[1536], owner[XULU_SAVE_PATH_BYTES], bankDetails[256];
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
        filemenu::showStep("Checking menu and backups...");
        const char *menu = filemenu::menuStatus({m.menu_bytes, m.menu_crc}, installed);
        const char *automatic = !config.load() ? "unknown" :
            config.prefs.value[browser::AutoXMenu] ? "on" : "off";
        const char *stockBoot = filemenu::firstBootFile(true);
        const char *xuluBoot = filemenu::firstBootFile(false);
        if (!nrio_asset_info(NRIO_ASSET_XMENU, &stock.bytes, &stock.crc)) stock = {};
        const char *cartBak = backupState(filemenu::backup, stock);
        char alternate[48];
        nrio_file_id cartStock{};
        const char *sdPath=filemenu::sdBackup;
        if (filemenu::identifyStock(filemenu::backup,stock,cartStock) &&
            !nrio_file_matches(sdPath,cartStock) &&
            nrio_file_matches(filemenu::stockPath(cartStock,alternate),cartStock))
            sdPath=alternate;
        const char *sdBak = backupState(sdPath, stock);
        const char *journal = filemenu::journalStatus(owner);
        filemenu::RestorePlan plan{};
        const char *reason = filemenu::reviewRestore(plan);
        filemenu::showStep("Checking banks and ECC...");
        bankDetails[0]=0;
        const char *banks = nrio_slot1_allowed() ? nrio_check_banks(bankDetails,sizeof bankDetails) : "Cart removed.";
        nrioTool_unmount_setup_cart();
        auto reads=nrio_reads;
        nrio_reads=previous;
        nrio_browser_ecc=oldECC;
        if (!nrio_slot1_allowed()) return;
        const char *restore=reason ? reason : plan.finishOnly ? "Ready to finish" :
                            plan.resume ? "Ready to resume" : "Ready";
        const char *version=bundle?filemenu::versionLabel({m.menu_bytes,m.menu_crc}):"-";
        const char *installedVersion=filemenu::versionLabel(installed);
        const char *comparison=bundle?menu:"Comparison unavailable";
        int len = snprintf(report,sizeof report,
            "N-Card checks / read only\nBundle %s %08lX %s\nCart   %s %08lX\n%s\n"
            "Stock boot %s\nXulu boot  %s\nAuto XMenu %s\n"
            "Cart backup %s\nSD backup   %s\nSave %s\n%s%s%sStock restore review\n%s\n%s\n%s\n"
            "Sectors %lu  corrected %lu\nECC bits %lu  retries %lu\nFailed reads %lu\n",
            version,(unsigned long)m.menu_crc,bundle?"OK":"FAILED",installedVersion,
            (unsigned long)installed.crc,comparison,stockBoot,xuluBoot,automatic,cartBak,sdBak,journal,
            *owner?"Save file ":"",owner,*owner?"\n":"",restore,banks,bankDetails,
            (unsigned long)reads.checked,(unsigned long)reads.corrected,(unsigned long)reads.code_bits,
            (unsigned long)reads.retries,(unsigned long)reads.failed);
        char path[24];
        bool saved=len>0 && (size_t)len<sizeof report && saveChecks(path,sizeof path,report,len);
        const char *receipt=saved?path:"SD report not verified";
        const char *leaf=strrchr(owner,'/');
        unsigned page=0;
        while (nrio_slot1_allowed()) {
            if (!page) {
                snprintf(pageText,sizeof pageText,
                         "%s\nBundle\t%s  %08lX\nCart\t%s  %08lX\nStock boot\t%s\n"
                         "Xulu boot\t%s\nAuto XMenu\t%s",
                         comparison,version,(unsigned long)m.menu_crc,installedVersion,
                         (unsigned long)installed.crc,stockBoot,xuluBoot,automatic);
                OperationPage(true,"Menu and startup    1 / 2",pageText,receipt,nullptr);
                snprintf(pageText,sizeof pageText,
                         "Cart backup\t%s\nSD backup\t%s\nSave journal\t%s\n%s%s%s#Stock restore\n%s",
                         cartBak,sdBak,journal,*owner?"File\t":"",leaf?leaf+1:owner,*owner?"\n":"",restore);
                OperationPage(false,"Saves and backups",pageText,"X Library    Left/Right    B Back",nullptr);
            } else {
                snprintf(pageText,sizeof pageText,"%s\n%s",banks,bankDetails);
                OperationPage(true,"4 Mbit banks    2 / 2",pageText,receipt,nullptr);
                snprintf(pageText,sizeof pageText,
                         "Sectors checked\t%lu\nCorrected data\t%lu\nECC bits\t%lu\n"
                         "Retries\t%lu\nFailed reads\t%lu\n%s",
                         (unsigned long)reads.checked,(unsigned long)reads.corrected,
                         (unsigned long)reads.code_bits,(unsigned long)reads.retries,
                         (unsigned long)reads.failed,reads.failed?"!Read errors detected":"");
                OperationPage(false,"Read statistics",pageText,"D-pad Left/Right    A/B Back",nullptr);
            }
            unsigned key;
            do {
                swiWaitForVBlank();
                if (!nrio_slot1_allowed()) return;
                scanKeys();
                key=keysDown()&(KEY_A|KEY_B|KEY_LEFT|KEY_RIGHT|(page ? 0 : KEY_X));
            } while (!key);
            if (key&(KEY_A|KEY_B)) return;
            if (key==KEY_X) libraryReport();
            else page^=1;
        }
    } else {
        nrio_reads=previous;
        nrio_browser_ecc=oldECC;
        fileResult("Cannot mount N-Card.");
    }
}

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
    OperationPage(false,"B7 review",selected?"Rechecking library...":"Scanning B7 files (read only)","B  Stop",nullptr);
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
        OperationPage(false,"B7 review","Scan stopped or incomplete.\nNo files changed.","A or B Back",nullptr);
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
        snprintf(pageText,sizeof pageText,"Games\t%u\nStale caches\t%u\nOrphan repairs\t%u\n"
                 "#Controls\nD-pad Up/Down   File\nD-pad Left/Right   Path",list->games,candidates,orphans);
        OperationPage(true,"B7 library",pageText,"Review before renaming",nullptr);
        if (!list->count) {
            OperationPage(false,"B7 review","No B7 files found.","A or B Back",nullptr);
            b7Input();
            break;
        }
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
        // Wrap by whole UTF-8 glyphs and use pixel widths for paging.
        unsigned pages=0, length=strlen(e.path);
        const char *next=e.path;
        char body[330]={};
        do {
            size_t used=0;
            for (int line=0;line<4 && *next;++line) {
                const char *begin=next;
                int width=0;
                while (*next) {
                    const char *probe=next;
                    int advance=ui::glyph(ui::next(probe))[0];
                    if (width+advance>224 || probe-begin>80) break;
                    next=probe;
                    width+=advance;
                }
                if (pages==offset && used+size_t(next-begin)+2<=sizeof body) {
                    memcpy(body+used,begin,next-begin);
                    used+=next-begin;
                    body[used++]='\n';
                }
            }
            if (pages==offset) body[used]=0;
            ++pages;
        } while (unsigned(next-e.path)<length && pages<512);
        snprintf(pageText,sizeof pageText,"File %u / %u\t%lu bytes\n#Path %u / %u\n%s%s",
                 index+1,list->count,(unsigned long)e.bytes,offset+1,pages,body,labels[e.state]);
        OperationPage(false,"B7 review",pageText,e.eligible()?"X Review rename    B Back":"B Back",nullptr);
        int key=b7Input();
        if (key&KEY_B) break;
        if (key&(KEY_UP|KEY_DOWN)) {
            index=(index+((key&KEY_UP)?list->count-1:1))%list->count;
            offset=0;
        } else if ((key&KEY_RIGHT) && offset+1<pages) ++offset;
        else if ((key&KEY_LEFT) && offset) --offset;
        else if (key==KEY_X && e.eligible()) {
            snprintf(pageText,sizeof pageText,"!Park one stale cache?\n%s\t%s\nRename .B74 to .B7K.\n"
                     "No space reclaimed.\nNext check may take longer.",e.card()?"Cart":"SD",strrchr(e.path,'/')+1);
            OperationPage(false,"Cache rename",pageText,"A  Confirm","B  Cancel");
            if (b7Input()!=KEY_A) continue;
            auto *again=new(std::nothrow) Review;
            bool ok=again && inspectB7(*again,&e);
            delete again;
            OperationPage(false,"Cache rename",ok?"Cache parked and verified.":"Stopped. Check .B74 and .B7K.","A or B Back",nullptr);
            b7Input();
            break;
        }
    }
    delete list;
}

void ReviewB7() {
    FileScreen screen("B7 review");
    auto previous=nrio_reads;
    bool old=nrio_browser_ecc;
    nrio_browser_ecc=true;
    nrio_reads={};
    reviewB7List();
    nrio_reads=previous;
    nrio_browser_ecc=old;
}
