#include <nds.h>
#include "../nrio-driver/ftl/read-stats.h"
#include "cart/slot1-watch.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "xulu-file-install.h"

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
        printf("\nBuild IDs (CRC32)\nBundle  %08lX\n",(unsigned long)manifest.menu_crc);
        if (installed.bytes) printf("Cart    %08lX\n",(unsigned long)installed.crc);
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
