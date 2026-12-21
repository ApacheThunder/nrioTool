// Compile as a host test. With --render, pass the original 256-color palette
// and indexed 256x192 backdrop on stdin to export three two-screen examples.
#include "ui/browser-art.h"
#include <cassert>

static uint8_t frame[256*192], art[256*192];
static uint16_t pal[256], original[256];

int main(int argc,char **argv) {
    bool render=argc==2 && !strcmp(argv[1],"--render");
    if (render) {
        assert(fread(original,sizeof original,1,stdin)==1);
        assert(fread(art,sizeof art,1,stdin)==1);
    }
    browserArt::colors(pal,original);
    for(unsigned i=15;i<256;i+=16) assert(pal[i]==0);
    browserArt::Canvas canvas{frame,art};
    BrowserView v{};
    v.tabs[0]="SD Card"; v.tabs[1]="N-Card"; v.tabCount=2;
    v.path="sd:/nrioFiles"; v.status="2 / 32     28,742 MiB free";
    v.total=32; v.selected=1; v.actions=v.opened=true;
    const char *names[]={"block0-004","Recovery backups","Themes","CHECK-CART.TXT","NAND-HEALTH.TXT","XuluDisk.nds"};
    for(unsigned i=0;i<BROWSER_ROWS;i++) v.rows[i]={names[i],i<3,false};
    auto draw=[&]() {
        canvas.topScreen(v);
        if (render) fwrite(frame,sizeof frame,1,stdout);
        canvas.bottomScreen(v);
        if (render) fwrite(frame,sizeof frame,1,stdout);
        if (v.total) assert(frame[(ROW_Y+9+ROW_H*(v.selected%BROWSER_ROWS))*256+6]==WORK_ACCENT);
    };
    if (render) fwrite(pal,sizeof pal,1,stdout);
    draw();
    v.path="cart:/Homebrew"; v.tab=1; v.selected=2; v.total=4; v.queued=true;
    v.status="2 files queued to copy";
    v.rows[0]={"Emulators",true,false};
    v.rows[1]={"File manager.nds",false,true};
    v.rows[2]={"A very long homebrew application name (Europe).nds",false,true};
    v.rows[3]={"Tools.nds",false,false};
    v.rows[4]={};v.rows[5]={};
    draw();
    v={}; v.path="sd:/";v.tabCount=2;v.tabs[0]="SD Card";v.tabs[1]="N-Card !";
    v.retry=v.atRoot=v.opened=true;v.status="N-Card offline    L/R to retry";
    draw();
    BrowserActions menu{{"Copy","Cut","Copy pending save","Check ROM launch","Rename","Delete","Extra"},0,0};
    v.tabs[1]="N-Card"; v.tab=1; v.path="cart:/Homebrew"; v.total=1;
    v.rows[0]={"File manager.nds",false,false};
    for(unsigned count=1;count<=ACTION_ROWS;++count) {
        menu.count=count;
        unsigned first=action_top(count);
        for(unsigned i=0;i<count;++i) {
            menu.selected=i;
            canvas.topScreen(v,&menu);
            if (render && count==6 && i==3) fwrite(frame,sizeof frame,1,stdout);
            canvas.actionScreen(menu);
            if (render && count==6 && i==3) fwrite(frame,sizeof frame,1,stdout);
            unsigned y=first+i*ACTION_STEP;
            assert(frame[(y+9)*256+6]==WORK_ACCENT);
            assert(action_hit(6,y,count)==i && action_hit(249,y+19,count)==i);
            assert(action_hit(6,y+20,count)==ACTION_ROWS);
            assert(action_hit(250,y,count)==ACTION_ROWS);
        }
    }
    assert(action_back(186,3) && action_back(249,24) && !action_back(185,3));
    auto present=[&](){ if (render) fwrite(frame,sizeof frame,1,stdout); };
    canvas.help("Copying files","Hold B   Stop batch",nullptr,nullptr,"Current file","My homebrew application.nds"); present();
    canvas.dialog("File 2 of 4","48 MiB of 80 MiB\nCopy ETA 01:02 528 KiB/s\nReused 512 KiB","Hold B to stop the batch",60,-1); present();
    assert(frame[50*256+148]==WORK_ACCENT && frame[50*256+150]==WORK_BG);
    canvas.help("Paste preview","A   Paste","B   Cancel",nullptr,"Selected folder","Homebrew"); present();
    canvas.dialog("Copy folder","4 files    96 MiB\nFrom\nsd:/Homebrew\nTo N-Card\ncart:/Homebrew\n1152 MiB free\nExisting files are kept.","A   Paste       B   Cancel",-1,-1); present();
    canvas.help("Transfer results","A / B    Back","X        Toggle file list","D-pad   Scroll file list","Batch summary",nullptr); present();
    canvas.dialog("Transfer results","Transfer finished\n\nCompleted: 4 of 4\nSkipped:   0\nFailed:    0\nWarnings:  0\nStill queued: 0","X   Completed files     B   Back",-1,-1); present();
    for (int i=0;i<=100;++i) canvas.dialog("Verify","Test","B   Cancel",i,-1);
    canvas.dialog("Destination exists","Skip\nKeep both\nReplace","A   Select       B   Stop batch",-1,1);
    assert(frame[69*256+9]==WORK_ACCENT);
    for(auto &label:v.tabs) label="Drive";
    for(unsigned tabs=1;tabs<=3;++tabs) {
        for(unsigned i=0;i<tabs;++i) {
            v.tabs[i]="Drive"; v.tabCount=tabs; v.tab=i;
            assert(browser_tab_hit(6+i*browser_tab_width(tabs),TAB_Y,tabs,i));
            assert(!browser_tab_hit(5+(i+1)*browser_tab_width(tabs),TAB_Y,tabs,i));
            draw();
        }
    }
    for (unsigned i=0;i<BROWSER_ROWS;i++) {
        unsigned y=ROW_Y+i*ROW_H;
        assert(browser_row_hit(6,y,7)==i && browser_row_hit(221,y+17,7)==i);
        assert(browser_row_hit(222,y,7)==BROWSER_ROWS && browser_row_hit(249,y,6)==i);
    }
    assert(browser_page_hit(226,42,false) && browser_page_hit(249,149,true));
    assert(!browser_page_hit(226,95,false) && !browser_page_hit(249,95,true));
    assert(browser_row_hit(6,150,7)==BROWSER_ROWS);
    if (!render) puts("PASS browser frames, long names, marks, empty folders, retry and touch bounds");
}
