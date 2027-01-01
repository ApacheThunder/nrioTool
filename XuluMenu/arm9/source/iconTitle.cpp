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
#include <zlib.h>
#include "browser-state.h"
#include "cheats.h"
#include "save-library.h"
#include "dsi-content.h"
#include "native/rom-map.h"
#include "../../dual/profiles.h"
#include "native/bw-profile.h"
#include "../../common/twl-native-boot.h"
#include "native/sdk5-layout.h"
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

static unsigned readSkin(Skin &skin,const char *name,Banner *icons) {
    unsigned loaded=0;
    if (strcmp(name,".")) {
        char folder[160];
        if (*name) snprintf(folder,sizeof(folder),"fat:/DSYSTEM/THEMES/%.95s",name);
        else strcpy(folder,"fat:/DSYSTEM");
        loaded=loadTheme(skin,folder,icons,!icons);
    } else if (icons) {
        for (int i=0;i<3;++i) icons[i].reset(false);
    }
    if (!(loaded&browser::Upper)) decompress(hbmenu_bannerBitmap,skin.top,LZ77);
    if (!(loaded&browser::Lower)) decompress(consolebgBitmap,skin.bottom,LZ77);
    return loaded;
}

// Do not hold artwork or browser buffers across pending save recovery.
static Skin *startup;
void iconTitleInit(bool messageOnly) {
    if (!messageOnly && strcmp(prefs.theme,".")) {
        startup=new(std::nothrow) Skin;
        if (startup) readSkin(*startup,prefs.theme,nullptr);
    }
    videoSetMode(MODE_4_2D);
    vramSetPrimaryBanks(VRAM_A_MAIN_BG, VRAM_B_MAIN_SPRITE, VRAM_C_LCD, VRAM_D_LCD);
    mainScreen=bgGetGfxPtr(bgInit(3,BgType_Bmp16,BgSize_B16_256x256,0,0));
    if (startup) memcpy(mainScreen,startup->top,sizeof startup->top);
    else decompress(hbmenu_bannerBitmap,mainScreen,LZ77Vram);
    bgUpdate();
    ui::label(mainScreen,8,136,240,"XuluMenu",
              startup && startup->legacy?startup->colors[Message]:white,ui::Center);
}

// initConsole sets the default palette and spinner, so apply the theme last.
void startupConsole() {
    if (!startup) {
        decompress(consolebgBitmap,touchScreen,LZ77Vram);
        return;
    }
    memcpy(touchScreen,startup->bottom,sizeof startup->bottom);
    ui::consoleInk(startup->colors[startup->legacy?Message:HeadText],
                   startup->colors[Head],startup->bottom[0]);
    xulu_spinner_colors(startup->wait);
    delete startup;
    startup=nullptr;
}

struct CachedBanner {
    Path path;
    Banner banner;
};
static CachedBanner *cache;
static unsigned nextSlot;
static unsigned idle;
static unsigned batteryFrames, noChargeSamples, invalidSamples;

// The ARM7 reports level and charging independently. A single 0x0f
// sample between charging samples must not flash the unplugged icon.
static unsigned batteryReading(unsigned previous) {
    const unsigned sample=getBatteryLevel()&0xff;
    if (!sample || sample==0xff) {
        if (invalidSamples<3) ++invalidSamples;
        return invalidSamples<3 ? previous : 0;
    }
    invalidSamples=0;
    if (sample&0x80) noChargeSamples=0;
    else if (noChargeSamples<3) ++noChargeSamples;
    return (sample&15) | ((sample&0x80) || ((previous&0x80) && noChargeSamples<3) ? 0x80 : 0);
}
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
    unsigned loaded=readSkin(s,name,view->icons);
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
    batteryFrames=noChargeSamples=invalidSamples=0;
    view->battery=batteryReading(0);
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
            const char *ext=strrchr(names[i],'.');
            if (ext && !strcasecmp(ext,".gba")) {
                // Show the runner icon, but identify the selected game.
                b.unit=0xfe;
                b.nand=false;
                memset(b.title,0,sizeof b.title);
                snprintf(b.title[0],sizeof b.title[0],"%.*s",int(ext-names[i]),names[i]);
                const char *runner=strrchr(path.c_str(),'/');
                snprintf(b.title[1],sizeof b.title[1],"%s",runner?runner+1:path.c_str());
            }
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
    if (banner.folder || banner.unit>3) return;
    const char *name=view->labels[view->active];
    auto kind=xuluNdsKind(name);
    if (kind!=XULU_NDS_RETAIL && kind!=XULU_NDS_TWL_ENHANCED && !(isDSiMode() && kind==XULU_NDS_TWL_ONLY)) return;
    bool enhanced=isDSiMode() && (kind==XULU_NDS_TWL_ONLY || (kind==XULU_NDS_TWL_ENHANCED && !forceDS(name)));
    unsigned selector=xulu_launch_selector(name,banner.gameCode);
    const char *types[]={"None","EEP 4 Kbit","EEP 64/512K","Flash 2 Mbit","Flash 4 Mbit"};
    if (selector>=5) return;
    if (banner.nand) { view->profile="Lab NAND"; return; }
    view->profile=types[selector];
    Path save;
    if (strlen(name)>sizeof(save)-6) { view->profile=nullptr; return; }
    strcpy(save,name);
    char *ext=strrchr(save,'.');
    if (!ext) { view->profile=nullptr; return; }
    strcpy(ext,enhanced && (kind==XULU_NDS_TWL_ONLY || prefs.value[SeparateDSiSaves])?".dsi.SAV":".SAV");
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
    view->stars=view->dsOverrides=0;
    view->modeHint=nullptr;
    idle=0;
    for (int i=0;i<view->count;++i) {
        Path full;
        bool resolved=absoluteName(names[i],full);
        if (resolved && favorites.find(full)>=0) view->stars|=1u<<i;
#ifndef XULU_BANK_CHECK
        if (!isDSiMode() || view->entries[i].unit!=2) continue;
        bool active=i==index%rows;
        bool forced=resolved && forcedDS.find(full)>=0;
        if ((!active && !forced) || xuluNdsKind(names[i])!=XULU_NDS_TWL_ENHANCED) continue;
        if (forced) view->dsOverrides|=1u<<i;
        if (active) view->modeHint=forced?"A DS  X Info  R Saves  B Back":"A DSi  X Info  R Saves  B Back";
#endif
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
    if (++batteryFrames>=10) {
        batteryFrames=0;
        power=batteryReading(power);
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
static void option(int row,const char *label,const char *value,bool current,int inset=0) {
    int pitch=value?15:19;
    int y=22+row*pitch+inset;
    if (current) View::rect(view->lower,4,y,248,pitch,browser::rgb(4,15,24));
    ui::label(view->lower,10,y+!value,value?109:235,label,current?white:ice);
    if (value) ui::label(view->lower,119,y,125,value,current?gold:ice,ui::Right);
}
static int input(int extra=0) {
    present(Frame::all<<Frame::strips);
    for (;;) {
        present(refreshHeader() | view->tickNotice()); scanKeys();
        int k=keysDownRepeat()&(KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT);
        k|=keysDown()&(KEY_B|KEY_A|KEY_START|KEY_SELECT|KEY_Y|extra);
        if (k) return k;
    }
}
static bool nativeBW(const char *name,const Banner &b,uint32_t bytes) {
#ifdef XULU_IRAI_MENU
    return b.unit==2 && !b.nand && bw_supported(name,b.gameCode,b.revision,bytes);
#else
    (void)name; (void)b; (void)bytes;
    return false;
#endif
}
// Inspect only a selected 4 Mbit title. The loader repeats these checks
// against the actual staged image before writing the overlay or banks.
static bool nativeBankFile(const char *name) {
    if (!name) return false;
    FILE *f=fopen(name,"rb");
    if (!f) return false;
    uint8_t h[0x238];
    bool ok=fread(h,1,sizeof h,f)==sizeof h && !h[0x96] && !h[0x97] &&
        (h[18]==2 || xulu_twl_only_cart(h)) && xulu_twl_word(h+0x34)==0x02380000 &&
        xulu_twl_word(h+0x38)==0x02380000;
    const unsigned n=ok?xulu_twl_word(h+0x3c):0;
    uint8_t *arm=n && n<=0x3c000 ? (uint8_t *)malloc(n) : nullptr;
    ok=arm && !fseek(f,xulu_twl_word(h+0x30),SEEK_SET) &&
       fread(arm,1,n,f)==n &&
       (sdk5_layout_for(arm,n) || sdk5_compact_bank(h,arm,n));
    free(arm);
    return !fclose(f) && ok;
}

#ifdef XULU_IRAI_MENU
static const char *bankOverride(const char *game,bool enabled,bool compactTitle) {
    char marker[512];
    if (strlen(game)>=sizeof marker) return "Path too long";
    strcpy(marker,game);
    char *ext=strrchr(marker,'.');
    if (!ext || strcasecmp(ext,".nds")) return "Choose an NDS file";
    strcpy(ext,".4MB");
    drawMenu("4 Mbit save override","A Confirm    B Cancel",nullptr);
    option(0,enabled?"Return to database type?":"Use 512 KiB Flash?",nullptr,true);
    option(2,"Only for 4 Mbit save games.",nullptr,false);
    option(3,compactTitle?"Use DS if DSi data is missing.":"Affects DS and DSi modes.",nullptr,false);
    option(4,"Existing saves stay in place.",nullptr,false);
    option(6,"Back up your saves first.",nullptr,false);
    int key;
    do { key=input(); } while (!(key&(KEY_A|KEY_B)));
    if (key!=KEY_A) return nullptr;
    if (!saves::idle()) return "Finish pending save first";
    saves::WriteScope write;
    struct stat st;
    if (enabled) {
        if (stat(marker,&st) || !S_ISREG(st.st_mode) || st.st_size || unlink(marker))
            return "Check .4MB file";
        return "Using database save type";
    }
    int fd=open(marker,O_CREAT|O_EXCL|O_WRONLY,0666);
    if (fd<0 || close(fd) || stat(marker,&st) || !S_ISREG(st.st_mode) || st.st_size)
        return "Cannot create .4MB file";
    return "4 Mbit override enabled";
}
#endif

static bool dualCandidate(const Banner &b,uint32_t bytes) {
#ifdef XULU_MENU
    uint32_t id;
    memcpy(&id,b.gameCode,4);
    return b.unit==2 && !b.nand && !b.revision && bytes>0x10000000 &&
           bytes<=0x20000000 && dual_lookup(id);
#else
    (void)b; (void)bytes;
    return false;
#endif
}

static const char *gameWarning(uint32_t bytes,bool only,bool nand,bool enhanced,unsigned type,
                               bool bw=false,const char *rom=nullptr) {
    if (only && (!enhanced || type!=4 || nand)) return nand?"NAND saves unsupported":"DSi-only: needs 4 Mbit layout";
    if (bytes>0x10000000u) return "Over 256 MiB map limit";
    if (nand) return "Requires virtual NAND saves";
    if (enhanced && bw && type!=4) return "Check 4 Mbit save setting";
    if (enhanced && type==4 && !bw && !nativeBankFile(rom)) return "Unknown ARM7 save layout";
    if (enhanced && bw) {
        struct stat prior;
        char ds[BW_NAME_BYTES];
        if (!rom || !bw_save_name(ds,rom,".SAV") || stat(ds,&prior) || !S_ISREG(prior.st_mode) || prior.st_size!=524288)
            return "Save in DS mode first";
    }
    return nullptr;
}

// Do this before leaving the browser, choosing cheats or opening a save.
// A return of zero means normal review should continue.
static int incompleteReview(const char *name,XuluNdsKind kind,bool *dsOnce,bool graphics) {
    if (kind!=XULU_NDS_TWL_ENHANCED && kind!=XULU_NDS_TWL_ONLY) return 0;
    const dsi_review r=dsi_review_file(name);
    if (!r.arm9i && !r.arm7i) return 0;
    const bool error=r.arm9i==DSI_IO || r.arm7i==DSI_IO;
    const bool only=kind==XULU_NDS_TWL_ONLY;
    bool supported=r.bytes<=0x10000000u;
#ifdef XULU_MENU
    if (!supported) supported=r.bytes<=0x20000000u && !r.revision && dual_lookup(r.code);
#endif
    const bool allow=!error && !only && !r.nand && r.ntr && supported && (dsOnce || !isDSiMode());
    const char *title=error?"ROM read error":"Incomplete ROM";
    const char *reason=error?"Could not check DSi data.":
        r.arm9i && r.arm7i?"ARM9i and ARM7i missing.":
        r.arm9i?"ARM9i missing or incomplete.":"ARM7i missing or incomplete.";
    const char *action=error?"Check the file and retry.":only?"DSi-only game. No DS mode.":
        r.nand?"NAND saves unsupported.":!r.ntr?"DS program is incomplete.":
        !supported?"Over the DS map limit.":"Use DS mode and the DS save.";
    const char *footer=allow?"A  Boot DS once    B  Back":"A / B  Back";
    if (graphics) {
        drawMenu(title,footer,nullptr);
        option(0,name,nullptr,false);
        option(2,reason,nullptr,true);
        option(4,action,nullptr,false);
        if (allow) option(5,"Launch setting stays the same.",nullptr,false);
    } else {
        ui::clearConsole();
        puts(title); puts(reason); puts(action); puts(footer);
    }
    int answer=0;
    do {
        if (graphics) answer=input();
        else { swiWaitForVBlank(); scanKeys(); answer=keysDown()&(KEY_A|KEY_B); }
    } while (!(answer&(KEY_A|KEY_B)));
    if (!allow || answer!=KEY_A) return -1;
    if (dsOnce) *dsOnce=true;
    return 1;
}

// The winter scene in one English revision-zero dump stalls on a
// damaged model. Check only its 16 KiB chunk. A matching XOV entry is
// advisory here; the loader verifies the entire overlay before mapping.
static bool winterMismatch(const char *name) {
    constexpr unsigned chunk=0x3657, size=16384;
    constexpr uint32_t bad=0x365c6704, good=0xddfb89fc;
    FILE *f=fopen(name,"rb");
    if (!f) return false;
    uint8_t *data=(uint8_t *)malloc(size);
    bool warn=data && !fseek(f,chunk*size,SEEK_SET) && fread(data,1,size,f)==size &&
              crc32(0,data,size)==bad;
    fclose(f);
    size_t n=strlen(name);
    char path[256];
    if (warn && n>4 && n<sizeof path && name[n-4]=='.') {
        memcpy(path,name,n-4);
        memcpy(path+n-4,".XOV",5);
        f=fopen(path,"rb");
        if (f) {
            const uint32_t *m=(const uint32_t *)data;
            if (fread(data,1,size,f)==size && m[0]==0x31564f58 && m[2]<=640 &&
                m[size/4-1]==crc32(0,data,size-4)) {
                for (unsigned i=0;i<m[2];i++) {
                    if (m[4+3*i]!=chunk || m[5+3*i]!=bad || m[6+3*i]!=good) continue;
                    if (!fseek(f,(i+1)*size,SEEK_SET) && fread(data,1,size,f)==size &&
                        crc32(0,data,size)==good) warn=false;
                    break;
                }
            }
            fclose(f);
        }
    }
    free(data);
    return warn;
}

// Advisory checks before leaving the picker. The loader still validates
// the selected file independently and never uses these values as a map.
bool browserLaunchReview(const char *name, bool *dsOnce,bool graphics) {
    if (dsOnce) *dsOnce=false;
    if (!graphics) return incompleteReview(name,xuluNdsKind(name),dsOnce,false)>=0;
    const Banner &b=view->entries[view->active];
    if (!b.nand && b.unit!=2 && b.unit!=3 && view->fileBytes<=0x10000000u) return true;
    auto kind=xuluNdsKind(name);
    int review=incompleteReview(name,kind,dsOnce,true);
    if (review) return review>0;
    if (dualCandidate(b,view->fileBytes)) {
        bool useDS=!isDSiMode() || forceDS(name);
        if (kind==XULU_NDS_TWL_ENHANCED && !memcmp(b.gameCode,"IRDO",4) &&
            winterMismatch(name)) {
            drawMenu("White 2 winter data","A  Continue    B  Back",nullptr);
            option(0,"Winter scene data mismatch",nullptr,true);
            option(2,"May freeze after rival naming.",nullptr,false);
            option(3,"Check your game backup.",nullptr,false);
            option(5,"A verified .XOV can fix this.",nullptr,false);
            int answer;
            do { answer=input()&(KEY_A|KEY_B); } while (!answer);
            if (answer!=KEY_A) return false;
        }
        if(dsOnce)*dsOnce=useDS;
        return true;
    }
    if (kind==XULU_NDS_HOMEBREW) return true;
    if (kind==XULU_NDS_TWL_ONLY && !isDSiMode()) return true; // existing homebrew fallback
#if defined(XULU_IRAI_PREVIEW) && !defined(XULU_IRAI_MENU)
    if (isDSiMode() && !memcmp(b.gameCode,"IRAI",4)) {
#ifdef XULU_IRAI_WRITE
        drawMenu("Native DSi save test","A  Start test    B  Back",nullptr);
        option(0,"Italian White - IRAI",nullptr,true);
        option(2,"Uses IRAI.dsi.SAV",nullptr,false);
        option(3,"Restores banks if needed.",nullptr,false);
        option(5,"Reopen XuluSwitch after saving.",nullptr,false);
#else
        drawMenu("Native DSi preview","A  Start preview    B  Back",nullptr);
        option(0,"Italian White - IRAI",nullptr,true);
        option(2,"Reads your existing DS save.",nullptr,false);
        option(3,"Saving is disabled.",nullptr,false);
        option(5,"Choose CONTINUA in game.",nullptr,false);
#endif
        int k;
        do { k=input(); } while (!(k&(KEY_A|KEY_B)));
        return k==KEY_A;
    }
#endif
    bool enhanced=isDSiMode() && (kind==XULU_NDS_TWL_ONLY || (kind==XULU_NDS_TWL_ENHANCED && !forceDS(name)));
    const char *warning=b.nand?"Requires virtual NAND saves":gameWarning(view->fileBytes,kind==XULU_NDS_TWL_ONLY,b.nand,enhanced,
                                    enhanced?xulu_launch_selector(name,b.gameCode):0,
                                    nativeBW(name,b,view->fileBytes),name);
    if (!warning) return true;
    bool canTry=b.nand && view->fileBytes<=0x10000000u &&
        (kind!=XULU_NDS_TWL_ONLY || (isDSiMode() && !memcmp(b.gameCode,"USKV",4)));
    // Only offer a one-shot fallback if the DS checks independently pass.
    const bool allowDS=dsOnce && kind==XULU_NDS_TWL_ENHANCED && enhanced && !gameWarning(view->fileBytes,false,b.nand,false,0);
    drawMenu("Launch check",allowDS?"A  DS mode once    B  Back":canTry?"B  Back    A  Launch anyway":"A / B  Back",nullptr);
    option(0,name,nullptr,false);
    option(2,warning,nullptr,true);
    if (allowDS) {
        option(4,prefs.value[SeparateDSiSaves]?"Uses the separate DS save.":"Uses the shared save.",nullptr,false);
        option(5,"Launch setting stays DSi.",nullptr,false);
    } else if (canTry) {
        option(4,"Use N-Card Lab 20 only.",nullptr,false);
        option(5,"No physical NAND saving.",nullptr,false);
    }
    else if (kind==XULU_NDS_TWL_ONLY) option(4,"Check Game Info with X.",nullptr,false);
    else if (view->fileBytes>0x10000000u) {
        option(4,"Check padding on your PC.",nullptr,false);
        option(5,"Use rom-map-audit.py",nullptr,false);
    }
    else option(4,"Press X and select DS mode.",nullptr,false);
    int key;
    do {key=input();} while (!(key&(KEY_A|KEY_B)));
    if (allowDS && key==KEY_A) { *dsOnce=true; return true; }
    return canTry && key==KEY_A;
}

static const char *repairFiles(const char *name) {
    Path file;
    size_t n=strlen(name);
    if (n<5 || n>=sizeof(file) || name[n-4]!='.') return "Unknown";
    memcpy(file,name,n-4);
    unsigned present=0;
    for (unsigned i=0;i<2;i++) {
        strcpy(file+n-4,i?".FX2":".FIX");
        struct stat st;
        if (stat(file,&st)) {
            if (errno!=ENOENT) return "Read error";
        } else {
            if (!S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size%16384 || st.st_size>1048576)
                return "Check files";
            present|=1u<<i;
        }
    }
    const char *labels[]={"None","FIX","FX2 only","FIX + FX2"};
    return labels[present];
}

#ifdef XULU_MENU
#include "cheat-picker.inc"
#endif
const char *browserLaunchMode(const char *name) {
    const auto kind=xuluNdsKind(name);
    if (kind==XULU_NDS_HOMEBREW) return "Select a retail game";
    Path path,save;
    if (!absoluteName(name,path) || strlen(name)+5>=sizeof(save)) return "Path too long";
    const Banner &b=view->entries[view->active];
    const bool only=kind==XULU_NDS_TWL_ONLY;
    const bool shared=kind==XULU_NDS_TWL_ENHANCED && !b.nand && !prefs.value[SeparateDSiSaves];
    const bool dual=dualCandidate(b,view->fileBytes);
    const bool canChoose=isDSiMode() && kind==XULU_NDS_TWL_ENHANCED;
    const bool stored=forcedDS.find(path)>=0;
    bool ds=stored,verbose=verboseGames.find(path)>=0;
    int selected=canChoose?0:1;
    char heading[48],mapping[32],size[16];
    snprintf(heading,sizeof heading,"%.4s   Rev %u   %s",(const char *)b.gameCode,
             unsigned(b.revision),only?"DSI":kind==XULU_NDS_TWL_ENHANCED?"DSi-E":"NDS");
    unsigned chunks=view->fileBytes/16384+(view->fileBytes%16384!=0);
    if(dual) strcpy(mapping,"2 x 256 MiB");
    else snprintf(mapping,sizeof mapping,"%u chunks",chunks);
    const char *repairs=repairFiles(name);
    const bool winter=dual && !memcmp(b.gameCode,"IRDO",4) && winterMismatch(name);
    const unsigned dsType=xulu_launch_selector(name,b.gameCode);
    const char *types[]={"None","EEP 4 Kbit","EEP 64/512K","Flash 2 Mbit","Flash 4 Mbit"};
    const bool bw=nativeBW(name,b,view->fileBytes);
    const bool compatible=isDSiMode() && !b.nand && (only || canChoose) &&
        (dual || view->fileBytes<=0x10000000u) && (bw || nativeBankFile(name));
    const bool candidate=compatible && dsType==4;
#ifdef XULU_IRAI_MENU
    // DS mode can use the marker even on a DS-only host. Native mode
    // still checks the ARM7i relocation records before any save setup.
    const bool compactTitle=!only && !b.nand && !b.revision && b.unit==2 &&
        !memcmp(b.gameCode,"VDEE",4) && view->fileBytes<=0x10000000u;
    const bool overrideOption=(compatible || compactTitle) && xulu_save_type(b.gameCode)!=4;
#endif
    for (;;) {
        bool enhanced=only?candidate:canChoose && !ds;
        unsigned type=dsType;
        const char *warning=dual?(type!=4?"Needs Flash 4 Mbit":
            winter?"Check winter scene data":nullptr):gameWarning(view->fileBytes,only,b.nand,enhanced,type,bw,name);
        strcpy(save,name);
        char *ext=strrchr(save,'.');
        if (!ext) return "Invalid filename";
        strcpy(ext,enhanced && (kind==XULU_NDS_TWL_ONLY || prefs.value[SeparateDSiSaves])?".dsi.SAV":".SAV");
        struct stat st;
        if (!type || (only && !candidate) || b.nand || (enhanced && type==4 && !candidate)) strcpy(size,"--");
        else if (!stat(save,&st)) formatBytes(size,(uint32_t)st.st_size);
        else strcpy(size,errno==ENOENT?"None":"Read error");
        drawMenu(heading,only?"B Back":"A Save   B Cancel   Start Reset",nullptr);
        option(0,"Launch mode",only?(candidate?"DSi (fixed)":"Unsupported"):enhanced?"DSi (default)":canChoose?"DS":"DS (fixed)",!only && selected==0);
        option(1,"Diagnostics",verbose?"Verbose":"Compact",!only && selected==1);
        if (!only) for (int x:{4,250})
            View::rect(view->lower,x,22+selected*15,2,15,browser::rgb(8,27,31));
        View::rect(view->lower,8,54,240,1,browser::rgb(8,20,27));
        option(2,"Save type",b.nand?"NAND":(only && !candidate) || type>=5?"Unknown":types[type],false,6);
        option(3,"On disk",size,false,6);
        option(4,"B7 map",mapping,false,6);
        option(5,"Repair files",repairs,false,6);
        const char *tail=save;
        while (*tail && ui::measure(tail)>230) ui::next(tail);
        if ((!only || candidate) && type && !b.nand && !(enhanced && type==4 && !candidate))
            ui::label(view->lower,10,121,235,tail,white);
        ui::label(view->lower,10,139,235,warning?warning:shared?"DS and DSi share this save.":dual?(enhanced?"Two maps. Separate DSi save.":"Two maps. Uses DS save."):canChoose?
            "DS and DSi saves are separate.":"Settings apply to this file only.",warning?gold:ice);
#ifdef XULU_MENU
#ifdef XULU_IRAI_MENU
        if (overrideOption)
            ui::label(view->lower,10,156,235,only?"Select: 4 Mbit override":"Select 4 Mbit    Y AR codes",ice);
        else
#endif
        if (!only) ui::label(view->lower,10,156,235,"Left/Right change   Y AR codes",ice);
#else
        if (!only) ui::label(view->lower,10,156,235,"D-pad Left/Right to change",ice);
#endif
        int k=input();
        if (k&KEY_B) return nullptr;
#ifdef XULU_IRAI_MENU
        if (k==KEY_SELECT && overrideOption) {
            const char *result=bankOverride(name,dsType==4,compactTitle);
            if (result) return result;
            continue;
        }
#endif
        if (only) continue;
#ifdef XULU_MENU
        if (k==KEY_Y) {
            if (enhanced && !candidate) return "AR needs DS or DSi 4 Mbit";
            ar_native=enhanced;
            cheatPicker(name);
            ar_native=0;
            continue;
        }
#endif
        if (k==KEY_START) {ds=false;verbose=false;continue;}
        if (k==KEY_A) return updateGame(path,ds,verbose);
        if (canChoose && (k&(KEY_UP|KEY_DOWN))) selected^=1;
        else if (k&(KEY_LEFT|KEY_RIGHT)) {
            if (selected) verbose=!verbose;
            else ds=!ds;
        }
    }
}
#ifndef XULU_BANK_CHECK
static void saveMessage(const char *title,const char *message) {
    drawMenu(title,"A / B  Back",nullptr);
    option(3,message,nullptr,true);
    while (!(input()&(KEY_A|KEY_B))) {}
}

static void saveDetails(const char *title,const char *leaf) {
    // The game and filename are fixed context, never picker rows.
    ui::label(view->lower,10,22,235,title,white);
    ui::label(view->lower,10,38,235,leaf,ice);
    View::rect(view->lower,8,56,240,1,browser::rgb(8,20,27));
}

static void drawSavePicker(const char *heading,const char *title,const char *leaf,
                           const saves::Item *items,int count,int current) {
    drawMenu(heading,"Up/Down  Pick   A Choose   B Back",nullptr);
    saveDetails(title,leaf);
    option(2,"Create verified backup",nullptr,current==0);
    if (!count) option(4,"No backups yet",nullptr,false);
    int first=current>5?current-5:0;
    for (int i=first;i<count && i<first+5;i++) {
        char line[32];
        items[i].label(line);
        option(3+i-first,line,nullptr,current==i+1);
    }
    int y=22+19*(current?2+current-first:2);
    for (int x:{4,250}) View::rect(view->lower,x,y,2,19,browser::rgb(8,27,31));
}

const char *browserSaves(const char *name) {
    auto kind=xuluNdsKind(name);
    if (kind!=XULU_NDS_RETAIL && kind!=XULU_NDS_TWL_ENHANCED && !(isDSiMode() && kind==XULU_NDS_TWL_ONLY)) return "Select a retail game";
    bool enhanced=isDSiMode() && (kind==XULU_NDS_TWL_ONLY || (kind==XULU_NDS_TWL_ENHANCED && !forceDS(name)));
    Path path;
    if (!absoluteName(name,path)) return "Path too long";
    uint8_t header[0x160];
    FILE *rom=fopen(name,"rb");
    if (!rom) return "Cannot open game";
    bool read=fread(header,1,sizeof header,rom)==sizeof header && !ferror(rom);
    if (fclose(rom) || !read) return "Cannot read game header";
    if (header[0x96] || header[0x97]) return "Use RetailSave in Lab 20";
    unsigned type=xulu_launch_selector(name,header+12);
    if (kind==XULU_NDS_TWL_ONLY && (type!=4 || !nativeBankFile(name)))
        return "Unsupported DSi cart layout";
    static saves::Library lib;
    bool shared=kind==XULU_NDS_TWL_ENHANCED && !prefs.value[SeparateDSiSaves];
    if (!lib.init(path,header,enhanced,type,shared)) return "Unsupported save or path";
    if (!lib.clean()) return "Pending save or recovery files";
    static saves::Item items[64];
    const auto &banner=view->entries[view->active];
    const char *title=banner.title[0][0]?banner.title[0]:name;
    const char *leaf=strrchr(lib.live,'/')+1;
    while (*leaf && ui::measure(leaf)>231) ui::next(leaf);
    char heading[48];
    snprintf(heading,sizeof heading,"Saves   %s   %s",lib.code,shared?"Shared":enhanced?"DSi":"DS");
    int current=0;
    for (;;) {
        int count=lib.list(items,64);
        if (count<0) return "Cannot list backups";
        current=0;
        for (;;) {
            drawSavePicker(heading,title,leaf,items,count,current);
            int key=input();
            if (key&KEY_B) return nullptr;
            if (key&KEY_UP) current=current?current-1:count;
            else if (key&KEY_DOWN) current=current==count?0:current+1;
            else if (key==KEY_A) break;
        }
        bool restore=current!=0;
        drawMenu(restore?"Restore backup?":"Create backup?",
                 restore?"A  Restore     B  Cancel":"A  Back up     B  Cancel",nullptr);
        saveDetails(title,leaf);
        char line[32];
        if (restore) {
            items[current-1].label(line);
            option(3,line,nullptr,true);
            option(5,"Current save will be backed up",nullptr,false);
            option(6,"before replacement.",nullptr,false);
        } else {
            option(3,"Copy current save to N-Card",nullptr,true);
            option(5,"DSYSTEM/BACKUPS",nullptr,false);
        }
        int key;
        do { key=input(); } while (!(key&(KEY_A|KEY_B)));
        if (key!=KEY_A) continue;
        drawMenu(heading,"Keep power connected",nullptr);
        option(3,restore?"Verifying and restoring...":"Creating and verifying...",nullptr,true);
        present(Frame::all<<Frame::strips);
        const char *result=restore?lib.restore(items[current-1],time(nullptr)):lib.backup(time(nullptr));
        saveMessage(heading,result?result:restore?"Save restored and verified":"Backup verified");
        if (restore || result) return nullptr;
    }
}
#endif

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
// Exercise the same label clipping and scrolling as the browser, without
// requiring files named in each script or changing the current theme.
static void textPreview() {
    drawMenu("Text preview","B  Back to settings",nullptr);
    const char *lines[]={"Montréal   España   München","Łódź   Český   İstanbul",
                         "Ελληνικά   Αθήνα","Русский   Київ","日本語   ひらがな   カタカナ",
                         "É  E\u0301    ガ  カ\u3099    ★  ™  €"};
    for (unsigned i=0;i<6;++i)
        ui::label(view->lower,10,25+18*i,236,lines[i],i%2?ice:white);
    View::rect(view->lower,8,135,240,1,browser::rgb(8,20,27));
    const char *sample="ゲーム / São Paulo / Warszawa / Θεσσαλονίκη / Москва.nds";
    const int travel=ui::measure(sample)-236;
    int offset=0,delta=1,hold=45;
    present(Frame::all<<Frame::strips);
    for (;;) {
        unsigned dirty=refreshHeader();
        if (hold==45 || (!hold && view->motion && travel>0)) {
            View::rect(view->lower,10,146,236,16,navy);
            ui::marquee(view->lower,10,146,236,sample,offset,gold);
            dirty|=Frame::span(146,16)<<Frame::strips;
        }
        if (hold) --hold;
        else if (view->motion && travel>0) {
            offset+=delta;
            if (!offset || offset==travel) {delta=-delta;hold=45;}
        }
        present(dirty);
        scanKeys();
        if (keysDown()&(KEY_A|KEY_B|KEY_SELECT)) return;
    }
}

void browserSettings() {
    Preferences original=prefs;
    const bool wasAlternate=view->skin.desktop==view->skin.alternate;
    int current=0,theme=scanThemes();
    const char *labels[]={"Volume","Animations","Clock","Touch","Start at","Startup sound","Launch log","Save details","Auto XMenu","Verbose boot","Check game data","Separate saves","Theme"};
    const char *volume[]={"Muted","25%","50%","75%","100%"};
    const char *note=nullptr;
    for (;;) {
        const char *heading=current==SeparateDSiSaves ?
            (prefs.value[SeparateDSiSaves]?"DS and DSi saves separate":"DS and DSi share one save") :
            current==CheckGameData ?
            (prefs.value[CheckGameData]?"Scan data on first launch":"Faster launch, fewer checks") :
            "XuluMenu   /   Settings";
        drawMenu(heading,current==Options?"A Preview    Start Save    B Cancel":"Select Text   Start Save   B Back",note);
        // Keep the footer clear when the theme row scrolls into view.
        const int first=current>9 ? current-9 : 0;
        for (int i=first;i<Options && i<first+10;++i) {
            bool on=prefs.value[i];
            const char *value=on?"On":"Off";
            if (i==Volume) value=volume[prefs.value[i]];
            if (i==Twelve) value=on?"12 hour":"24 hour";
            if (i==Resume) value=on?"Last title":"Root";
            option(i-first,labels[i],value,current==i);
        }
        if (Options<first+10) option(Options-first,labels[Options],missingTheme?"Unavailable":theme==0?"DSYSTEM":theme==1?"Built-in":themes[theme],current==Options);
        int k=input();
        note=nullptr;
        if (k==KEY_SELECT) { textPreview(); continue; }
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
bool browserLibrary(Path &choice,bool *gba) {
    if (gba) *gba=false;
    int tab=0,index=0;
    const char *note=nullptr;
    for (;;) {
        Shelf &items=tab?recent:favorites;
        drawMenu(tab?"Recent launches":"Favorites","<> Tab  A Go  X GBA  Y Remove  B Back",note);
        note=nullptr;
        if (!items.count) option(0,tab?"No launches yet":"Press Y on a file to add it",nullptr,false);
        for (int i=index/7*7;i<items.count && i<index/7*7+7;++i)
            option(i%7,strrchr(items.items[i],'/')+1,nullptr,i==index);
        if (items.count) ui::label(view->lower,8,156,240,items.items[index],gold);
        int k=input(KEY_X);
        if (gba && k==KEY_X) { *gba=true; return false; }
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
    ui::consoleInk(view->ink(HeadText),view->skin.colors[Head],view->bottom[0]);
    present(Frame::all<<Frame::strips);
    delete[] cache; cache=nullptr;
    delete view;
    view=nullptr;
    ui::clearConsole();
}
