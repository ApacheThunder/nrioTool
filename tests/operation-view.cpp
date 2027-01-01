// Run without arguments for bounds checks or --render with the indexed
// background and its palette on stdin (palette first).
#include "ui/operation-view.h"
#include <cassert>
#include <initializer_list>

static uint8_t pixels[256*192], art[256*192];
static uint16_t pal[256], original[256];

int main(int argc,char **argv) {
    bool render=argc==2 && !strcmp(argv[1],"--render");
    if (render) {
        assert(fread(original,sizeof original,1,stdin)==1);
        assert(fread(art,sizeof art,1,stdin)==1);
    }
    browserArt::colors(pal,original);
    if (render) fwrite(pal,sizeof pal,1,stdout);
    browserArt::Canvas canvas{pixels,art};
    for (bool automatic : {false,true}) {
        operation::startup(canvas,automatic);
        assert(pixels[96*256+35]==picker::artIndex(art[96*256+35]));
        assert(pixels[96*256+36]==WORK_EDGE && pixels[96*256+219]==WORK_EDGE);
        assert(pixels[76*256+40]==WORK_FOCUS && pixels[100*256+40]==WORK_PANEL);
        assert(ui::measure(automatic?"Launching XuluMenu":"Checking Cart")<=176);
        for (int top : {76,100}) {
            const int fill=top==76?WORK_FOCUS:WORK_PANEL;
            int left=256,right=-1;
            for (int y=top;y<top+16;y++) for (int x=38;x<218;x++) {
                if (pixels[y*256+x]==fill) continue;
                if (x<left) left=x;
                if (x>right) right=x;
            }
            assert(right>left && left+right>=252 && left+right<=258);
        }
    }
    auto page=[&](const char *title,const char *body,const char *prompt,const char *cancel=nullptr) {
        assert(ui::measure(title)<=236);
        assert(ui::measure(prompt)<=(cancel?147:244));
        if (cancel) assert(ui::measure(cancel)<=84);
        operation::render(canvas,title,body,prompt,cancel);
        if (render) fwrite(pixels,sizeof pixels,1,stdout);
        if (cancel) assert(pixels[177*256+6]==WORK_ACCENT);
    };
    page("Replace safe mode","!Replace safe mode?\nThe cart may fail to boot if\nthe ROM is incompatible.\n"
         "Both boot maps stay in place.\n#Backup folder\nsd:/nrioFiles/region-999\nKeep power connected.",
         "L + R + A   Write","B   Cancel");
    page("Back up FAT image","Logical sectors\t8388607\nSize\t4194304 KiB\n#Save to sd:/nrioFiles\n"
         "nrio_fatimage_dump.bin\nCart access is read only.","A  Save","B  Cancel");
    page("Saving FAT image","Copied\t99%\n8388606 of 8388607 sectors\nKeep power connected.","B  Cancel");
    page("FAT backup stopped","SD write failed.\n8388606 of 8388607 sectors\nPartial file removed.","A / B  Back");
    page("Dumping cart data","safe-original-999.nds\nBlock 2048 of 2048","B  Cancel");
    page("Building update file","update_converted.bin\nSectors remaining\t3840","Please wait");
    for (auto line: {"nrio_fatimage_dump.bin","8388606 of 8388607 sectors",
                     "Check free space and any","sd:/nrioFiles/GM9Nrio.nds","safe-original-999.nds"})
        assert(ui::measure(line)<=228);
    page("Review passed","Sunny Flash recovery\nTarget\tXuluDisk 0.6.3\nSource\tBuilt in\n"
         "Blocks checked\t3\nInterrupted uDisk found\n#Next, return and select\nInstall / update XuluDisk","A / B   Back");
    page("Sunny Flash recovery","!Repair interrupted uDisk?\nXuluDisk 0.6.3 / 3 blocks\nBackup of incomplete firmware\n"
         "sd:/nrioFiles/region-999\nNo stock restore from this copy.\nKeep power connected.\nHold L and R, then press A.",
         "L + R + A   Write","B   Cancel");
    page("Install XuluMenu","Install or update xmenu.dat.\nKeep stock menu backups on\nthe cart and SD card.\n"
         "Game saves stay in place.\n#After success\nChoose Install XuluDisk.","A  Install","B  Cancel");
    page("Cannot read uDisk","Cart reads failed or differed.\nPower off, reseat the cart,\n"
         "then run Check Cart.\nNo firmware changes.","A / B   Back");
    page("Write stopped","!Update incomplete\nVerified blocks\t2 / 3\nDo not retry or format.\n"
         "#Keep this backup folder\nsd:/nrioFiles/region-999\nKeep any older backups too.","A / B   Back");
    page("Write complete","XuluDisk 0.6.3 verified.\nSafe mode kept.\n#Keep your backup folder\n"
         "sd:/nrioFiles/region-999\nPower off. Hold L + R when\nstarting the N-Card to check\nrecovery.","A / B   Back");
    for (const char *line: {"Install / update XuluDisk","No stock restore from this copy.",
                            "Keep any older backups too.","sd:/nrioFiles/region-999",
                            "starting the N-Card to check","Backup of incomplete firmware",
                            "XuluDisk 0.6.3 / 3 blocks","Keep stock menu backups on"})
        assert(ui::measure(line)<=228);
    page("Restore stock XMenu","#Stock source\ncart:/DSYSTEM/XMENU.BAK\nStock CRC32\tD766D235\n"
         "XuluMenu CRC32\tC8806839\n#SD rollback file\nsd:/nrioFiles/C8806839.XUL","Read-only review");
    page("Confirm restore","!Replace cart:/xmenu.dat?\nRestore the verified stock menu.\n"
         "Stock boot\txmenu.dat\nXulu boot\txmenu.dat\nuDisk and saves unchanged.\nKeep power connected.",
         "A   Restore","B   Cancel");
    page("File installation","#Target\ncart:/xmenu.dat\n#Stock backup\ncart:/DSYSTEM/XMENU.BAK\n"
         "#SD backup\nsd:/nrioFiles/XMENU.BAK","uDisk and game saves stay in place");
    page("Install XuluMenu","Checking N-Card...\nExisting XuluMenu detected.\nVerifying stock backups...\n"
         "Cart XMENU.BAK verified.\nUpdating xmenu.dat...","Keep power connected");
    page("Install XuluDisk 0.5","!Write hidden firmware?\nBlocks\t4\n#Backup location\nsd:/nrioFiles/region-023\n"
         "Review the warning above.\nKeep power connected.\nHold L and R, then press A.","L + R + A   Write","B   Cancel");
    page("Writing firmware","Block\t2 / 4\nAddress\t0x000C0000\nWriting and verifying...\n!Do not interrupt power.",
         "Keep power connected");
    page("Menu and startup    1 / 2","Matches bundle\nBundle\t3d606f6  C8806839\nCart\t3d606f6  C8806839\n"
         "Stock boot\txmenu.dat\nXulu boot\txmenu.dat\nAuto XMenu\ton","sd:/QA000.TXT");
    page("Saves and backups","Cart backup\tverified\nSD backup\tverified\nSave journal\tIdle\n"
         "#Stock restore\nReady","X Library    Left/Right    B Back");
    page("4 Mbit banks    2 / 2","Registered. Both reads match.\nBank ECC verified.\nPages per block\t128\n"
         "Low bank\t00400000  data\nHigh bank\t00440000  data","sd:/QA000.TXT");
    page("Read statistics","Sectors checked\t8113\nCorrected data\t0\nECC bits\t0\nRetries\t0\n"
         "Failed reads\t0","D-pad Left/Right    A/B Back");
    page("Saves and backups","Cart backup\tverified\nSD backup\tverified\nSave journal\tBanked pending\n"
         "File\tIRAI.dsi.SAV\n#Stock restore\nPending save or journal error.\nFinish save in XuluMenu first.",
         "D-pad Left/Right    A/B Back");
    page("Library report","Report verified\nsd:/LIB000.CSV\nRetail headers\t24\nOther .nds files\t2",
         "No N-Card changes");
    page("SRAM battery check","A  Save new baseline to SD\nX  Compare latest baseline\n!Other use may change SRAM.",
         "A Save   X Compare   B Back");
    assert(ui::measure("Power off, wait, then compare.")<=228);
    assert(ui::measure("Boot XMenu/XuluMenu")<=209);
    assert(ui::measure("cart:/DSYSTEM/XMENU.BAK")<=228);
    assert(ui::measure("sd:/nrioFiles/C8806839.XUL")<=228);
    assert(ui::measure("Stock is installed. Keep SD copy.")<=228);
    if (!render) puts("PASS operation panels, confirmation controls, backup and rollback path widths");
}
