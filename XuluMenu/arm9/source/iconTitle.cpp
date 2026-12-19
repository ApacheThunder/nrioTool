/*-----------------------------------------------------------------
 Copyright (C) 2005 - 2013
	Michael "Chishm" Chisholm
	Dave "WinterMute" Murphy
	Claudio "sverx"
	Michael "mtheall" Theall

 This program is free software; you can redistribute it and/or
 modify it under the terms of the GNU General Public License
 as published by the Free Software Foundation; either version 2
 of the License, or (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

------------------------------------------------------------------*/

#include <nds.h>
#include <new>
#include <dirent.h>
#include <errno.h>
#include "browser-state.h"
#include "menu-audio.h"
#include "retail-header.h"
extern "C" {
#include "native/save-type.h"
}
#include <unistd.h>
#include <limits.h>
#include <sys/statvfs.h>
#include "args.h"
#include "iconTitle.h"
#include "native/compact-stdio.h"
#include "browser-frame.h"
#include "ui-font.h"
#include "hbmenu_banner.h"
#include "consolebg.h"

using namespace browser;
static Frame *view;
static Pixel *mainScreen;
// BG3 base 2 follows the console's 32 KiB character and map area.
static Pixel *const touchScreen=BG_GFX_SUB+16384;

static void present(unsigned dirty) {
    // Finish all CPU drawing and cache maintenance before waiting for blank.
    if (dirty) view->transfer(dirty,[](bool,int,const Pixel *src,unsigned bytes) {
        DC_FlushRange(src,bytes);
    });
    swiWaitForVBlank();
    if (dirty) view->transfer(dirty,[](bool lower,int at,const Pixel *src,unsigned bytes) {
        dmaCopyWords(3,src,(lower?touchScreen:mainScreen)+at,bytes);
    });
}

void iconTitleInit() {
    videoSetMode(MODE_4_2D);
    vramSetPrimaryBanks(VRAM_A_MAIN_BG, VRAM_B_MAIN_SPRITE, VRAM_C_LCD, VRAM_D_LCD);
    mainScreen=bgGetGfxPtr(bgInit(3,BgType_Bmp16,BgSize_B16_256x256,0,0));
    decompress(hbmenu_bannerBitmap,mainScreen,LZ77Vram);
    bgUpdate();
    ui::label(mainScreen,8,136,240,"XuluMenu",white,ui::Center);
}

struct CachedBanner {
    Path path;
    Banner banner;
};
static CachedBanner *cache;
static unsigned nextSlot;
static unsigned idle;
static int batteryFrames;
static bool missingTheme;
static char themes[32][96];
static int themeCount;

static void applySettings() {
    view->motion=prefs.value[Motion];
    view->twelve=prefs.value[Twelve];
    if (!prefs.value[SaveDetails]) view->profile=nullptr;
    menuVolume(prefs.value[Volume]);

}

static bool loadSkin(const char *name) {
    Skin &s=view->skin;
    s.~Skin();
    new(&s) Skin;
    char folder[160];
    unsigned loaded=0;
    if (strcmp(name,".")) {
        if (*name) snprintf(folder,sizeof(folder),"fat:/DSYSTEM/THEMES/%.95s",name);
        else strcpy(folder,"fat:/DSYSTEM");
        loaded=loadTheme(s,folder,view->icons);
    } else for (auto &icon:view->icons) icon.reset(false);
    if (!(loaded&browser::Upper)) decompress(hbmenu_bannerBitmap,s.top,LZ77);
    if (!(loaded&browser::Lower)) decompress(consolebgBitmap,s.bottom,LZ77);
    xulu_spinner_colors(s.wait);
    return !*name || !strcmp(name,".") || loaded;
}

bool browserInit() {
    view=new(std::nothrow) Frame;
    if (!view) return false;
    cache=new(std::nothrow) CachedBanner[12];
    if (cache) for (int i=0;i<12;++i) cache[i].path[0]=0;
    applySettings();
    fifoSendValue32(FIFO_USER_02,1);
    view->battery=getBatteryLevel()&0xff;
    batteryFrames=0;
    struct statvfs fs={};
    if (statvfs("fat:/",&fs)==0)
        view->freeBytes=availableBytes(fs.f_blocks,fs.f_bavail,fs.f_frsize?fs.f_frsize:fs.f_bsize);
    missingTheme=!loadSkin(prefs.theme);
    // An absent Theme key must never opt into another launcher's DSYSTEM skin.
    if (prefs.firstTheme && missingTheme) {
        // loadSkin already restored both built-in backgrounds.
        strcpy(prefs.theme,".");
        missingTheme=false;
    }
    prefs.firstTheme=false;
    ui::clearConsole();
    return true;
}

void browserPage(int count,const char *names[],const bool dirs[]) {
    view->count=count;
    for (int i=0;i<count;++i) {
        Banner &b=view->entries[i];
        b.reset(dirs[i]);
        if (dirs[i]) continue;
        Path full;
        bool cached=cache && absoluteName(names[i],full);
        if (cached) {
            int j=0;
            while(j<12 && strcmp(cache[j].path,full)) ++j;
            if (j<12) { b=cache[j].banner; continue; }
        }
        std::string path;
        if (!argsNdsPath(names[i],path)) {
            const char *ext=strrchr(names[i],'.');
            if (!ext || strcasecmp(ext,".app")) continue;
            path=names[i];
        }
        FILE *f=fopen(path.c_str(),"rb");
        if (f) {
            b.load(f);
            fclose(f);
            if (cached && !b.damaged) {
                auto &slot=cache[nextSlot++%12];
                strcpy(slot.path,full);
                slot.banner=b;
            }
        }
    }
}

// Resolve metadata after the cursor settles. Never create or import a save.
static void showSave() {
    if (!prefs.value[SaveDetails] || !view->count) return;
    const Banner &banner=view->entries[view->active];
    if (banner.folder || banner.unit>2) return;
    const char *name=view->labels[view->active];
    auto kind=xuluNdsKind(name);
    if (kind!=XULU_NDS_RETAIL && kind!=XULU_NDS_TWL_ENHANCED) return;
    bool enhanced=isDSiMode() && kind==XULU_NDS_TWL_ENHANCED;
    unsigned selector=enhanced?xulu_save_type(banner.gameCode):xulu_launch_selector(name,banner.gameCode);
    const char *types[]={"None","EEP 4 Kbit","EEP 64/512K","Flash 2 Mbit","Flash 4 Mbit"};
    if (selector>=5) return;
    view->profile=types[selector];
    Path save;
    if (strlen(name)>sizeof(save)-6) { view->profile=nullptr; return; }
    strcpy(save,name);
    char *ext=strrchr(save,'.');
    if (!ext) { view->profile=nullptr; return; }
    strcpy(ext,enhanced?".dsi.SAV":".SAV");
    struct stat st;
    if (!stat(save,&st) && S_ISREG(st.st_mode)) formatBytes(view->saveSize,uint32_t(st.st_size));
    else strcpy(view->saveSize,errno==ENOENT?"None":"--");
    view->saveInfo();
}

void browserShow(int index,int total,const char *names[],uint32_t fileBytes,bool slide,const char *notice) {
    char path[PATH_MAX];
    if (!getcwd(path,sizeof(path))) strcpy(path,"N-Card");
    if (!slide) view->skin.desktop=view->skin.bottom;
    view->profile=nullptr;
    view->stars=0;
    idle=0;
    for (int i=0;i<view->count;++i) {
        Path full;
        if (absoluteName(names[i],full) && favorites.find(full)>=0) view->stars|=1u<<i;
    }
    view->compose(path,names,index,total,fileBytes,time(nullptr),slide);
    if (notice) view->notice(notice);
    present(Frame::all | (Frame::all<<Frame::strips));
}

// Poll even when an overlay owns the lower screen. Only republish the
// top strip when the wall clock or the power-management flags change.
static unsigned refreshHeader() {
    time_t stamp=view->now;
    if (++view->clockFrames>=12) {
        view->clockFrames=0;
        stamp=time(nullptr);
    }
    unsigned power=view->battery;
    if (++batteryFrames>=30) {
        batteryFrames=0;
        power=getBatteryLevel()&0xff;
    }
    if (power==view->battery && stamp==view->now) return 0;
    view->battery=power;
    view->clockBar(stamp);
    return Frame::span(0,16);
}

bool browserFrame() {
    unsigned dirty=refreshHeader();
    dirty|=view->tick(view->now);
    if (++idle==15) {
        showSave();
        if (view->profile) dirty|=Frame::span(44,32);
    }
    present(dirty);
    return view->step==Frame::duration;
}

static void drawMenu(const char *heading,const char *footer,const char *notice) {
    view->noticeFrames=0;
    auto *screen=view->lower;
    View::rect(screen,0,0,256,192,navy);
    View::rect(screen,0,0,256,21,browser::rgb(4,12,21));
    ui::label(screen,9,2,240,heading,white);
    ui::label(screen,4,176,248,footer,ice,ui::Center);
    if (notice) view->notice(notice);
}
static void option(int row,const char *label,const char *value,bool current) {
    int pitch=value?15:19;
    int y=22+row*pitch;
    if (current) View::rect(view->lower,4,y,248,pitch,browser::rgb(4,15,24));
    ui::label(view->lower,10,y+!value,value?109:235,label,current?white:ice);
    if (value) ui::label(view->lower,119,y,125,value,current?gold:ice,ui::Right);
}
static int input() {
    present(Frame::all<<Frame::strips);
    for (;;) {
        present(refreshHeader() | view->tickNotice()); scanKeys();
        int k=keysDownRepeat()&(KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT);
        k|=keysDown()&(KEY_B|KEY_A|KEY_START|KEY_SELECT|KEY_Y);
        if (k) return k;
    }
}
static int cycle(int index,int n,int k) {
    return (index+((k&(KEY_UP|KEY_LEFT))?n-1:1))%n;
}

static int scanThemes() {
    int selected=0;
    themeCount=2;
    themes[0][0]=0; strcpy(themes[1],".");
    DIR *dir=opendir("fat:/DSYSTEM/THEMES");
    if (dir) {
        while (themeCount<32) {
            auto *e=readdir(dir);
            if (!e) break;
            const char *n=e->d_name;
            if (*n=='.' || strlen(n)>=sizeof(themes[0])) continue;
            char path[160];
            snprintf(path,sizeof(path),"fat:/DSYSTEM/THEMES/%.95s",n);
            struct stat st;
            if (stat(path,&st) || !S_ISDIR(st.st_mode)) continue;
            strcpy(themes[themeCount],n);
            if (!strcasecmp(n,prefs.theme)) selected=themeCount;
            ++themeCount;
        }
        closedir(dir);
    }
    return !strcmp(prefs.theme,".")?1:selected;
}
void browserSettings() {
    Preferences original=prefs;
    const bool wasAlternate=view->skin.desktop==view->skin.alternate;
    int current=0,theme=scanThemes();
    const char *labels[]={"Volume","Animations","Clock","Touch","Start at","Startup sound","Launch log","Save details","Auto XMenu","Theme"};
    const char *volume[]={"Muted","25%","50%","75%","100%"};
    const char *note=nullptr;
    for (;;) {
        drawMenu("XuluMenu   /   Settings",current==Options?"A Preview    Start Save    B Cancel":"<> Change    Start Save    B Cancel",note);
        for (int i=0;i<Options;++i) {
            bool on=prefs.value[i];
            const char *value=on?"On":"Off";
            if (i==Volume) value=volume[prefs.value[i]];
            if (i==Twelve) value=on?"12 hour":"24 hour";
            if (i==Resume) value=on?"Last title":"Root";
            option(i,labels[i],value,current==i);
        }
        option(Options,labels[Options],missingTheme?"Unavailable":theme==0?"DSYSTEM":theme==1?"Built-in":themes[theme],current==Options);
        int k=input();
        note=nullptr;
        if (k&KEY_B) {
            prefs=original;
            missingTheme=!loadSkin(prefs.theme);
            if (wasAlternate) view->skin.flip();
            applySettings();
            return;
        }
        if (k&KEY_START) {
            if (missingTheme) { note="Choose a valid theme"; continue; }
            if (storeState(true)) {
                view->skin.desktop=view->skin.bottom;
                if (wasAlternate && !strcmp(original.theme,prefs.theme)) view->skin.flip();
                return;
            }
            note=stateError();
            continue;
        }
        if (k&(KEY_UP|KEY_DOWN)) current=cycle(current,Options+1,k);
        else if (k&(KEY_LEFT|KEY_RIGHT|KEY_A)) {
            if (current==Options) {
                if (!(k&KEY_A)) theme=cycle(theme,themeCount,k);
                strcpy(prefs.theme,themes[theme]);
                missingTheme=!loadSkin(prefs.theme);
            } else {
                int &v=prefs.value[current];
                v=cycle(v,current==Volume?5:2,k);
            }
            applySettings();
            view->compose("Theme preview",view->labels,view->lastIndex,
                          view->directorySize,view->fileBytes,time(nullptr));
            if (current==SaveDetails && prefs.value[SaveDetails]) showSave();
            present(Frame::all);
            if (current==Options && (k&KEY_A)) {
                while ((input()&(KEY_LEFT|KEY_RIGHT)) && view->skin.alternate) {
                    view->skin.flip();
                    view->compose("Theme preview",view->labels,view->lastIndex,
                                  view->directorySize,view->fileBytes,time(nullptr));
                }
            }
        }
        menuCue(MENU_SELECT);
    }
}

// A confirmed shortcut is resolved again by the browser before changing folder.
bool browserLibrary(Path &choice) {
    int tab=0,index=0;
    const char *note=nullptr;
    for (;;) {
        Shelf &items=tab?recent:favorites;
        drawMenu(tab?"Recent launches":"Favorites","<> Tab   A Locate   Y Remove   B Back",note);
        note=nullptr;
        if (!items.count) option(0,tab?"No launches yet":"Press Y on a file to add it",nullptr,false);
        for (int i=index/7*7;i<items.count && i<index/7*7+7;++i)
            option(i%7,strrchr(items.items[i],'/')+1,nullptr,i==index);
        if (items.count) ui::label(view->lower,8,156,240,items.items[index],gold);
        int k=input();
        if (k&(KEY_SELECT|KEY_B)) return false;
        if (k&(KEY_LEFT|KEY_RIGHT)) { tab^=1; index=0; continue; }
        if (!items.count) continue;
        if (k&KEY_Y) {
            if (!updateLibrary(items,index)) note=stateError();
            if (index>=items.count && index) --index;
        } else if (k&KEY_A) {
            struct stat st;
            if (stat(items.items[index],&st) || !S_ISREG(st.st_mode)) { note="File missing"; continue; }
            strcpy(choice,items.items[index]);
            return true;
        } else if (k&(KEY_UP|KEY_DOWN)) index=cycle(index,items.count,k);
    }
}

void browserClose() {
    fifoSendValue32(FIFO_USER_02,0);
    memcpy(view->bottom,view->skin.desktop,sizeof(view->skin.bottom));
    view->bar(view->bottom,0,0,Head,ui::statusHeight);
    ui::consoleInk(view->ink(HeadText),view->bottom[0]);
    present(Frame::all<<Frame::strips);
    delete[] cache; cache=nullptr;
    delete view;
    view=nullptr;
    ui::clearConsole();
}
