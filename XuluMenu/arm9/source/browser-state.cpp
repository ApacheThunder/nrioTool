#include "browser-state.h"
#include "twl-launch.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include "native/compact-stdio.h"
#ifndef ARM9
#define fiprintf fprintf
#endif

namespace browser {
Preferences prefs;
Shelf favorites={},recent={},forcedDS={},verboseGames={};
bool verboseLaunch=false;
#ifndef XULU_BRIDGE
extern "C" bool xulu_check_game_data(void) { return prefs.value[CheckGameData]!=0; }
extern "C" bool xulu_verbose_launch(void) { return verboseLaunch; }
#endif
extern "C" void xulu_report_slot(uint32_t slot,uint32_t entries,bool reused) {
    if (!verboseLaunch) return;
    printf("B7 %08lX %s\n%lu map entries\n",(unsigned long)slot,
           reused?"reused":"published",(unsigned long)entries);
}
static const char *files[][3]={
    {"fat:/DSYSTEM/XULU.LST","fat:/DSYSTEM/XULU.LNW","fat:/DSYSTEM/XULU.LBK"},
    {"fat:/DSYSTEM/XULU.INI","fat:/DSYSTEM/XULU.CNW","fat:/DSYSTEM/XULU.CBK"}
};

bool absoluteName(const char *name,Path &out) {
    if (!getcwd(out,pathSize)) return false;
    size_t n=strlen(out);
    if (!n || n+strlen(name)+2>pathSize) return false;
    if (out[n-1]!='/') strcat(out,"/");
    strcat(out,name);
    return true;
}
bool forceDS(const char *name) {
    Path path;
    return forcedDS.count && absoluteName(name,path) && forcedDS.find(path)>=0;
}
bool splitLocation(const char *path,Path &folder,const char *&leaf) {
    if (!strncasecmp(path,"fat:/",5)) path+=4;
    if (*path!='/' || strpbrk(path,":\\\r\n") || strstr(path,"/../") ||
        strlen(path)>=pathSize) return false;
    const char *base=strrchr(path,'/')+1;
    if (!*base || *base=='.') return false;
    memcpy(folder,path,base-path);
    folder[base-path]=0;
    leaf=base;
    return true;
}
void readState() {
    for (int kind=0;kind<=1;++kind) {
        FILE *f=fopen(files[kind][0],"rb");
        if (!f) f=fopen(files[kind][2],"rb");
        if (!f) continue;
        char line[pathSize+20];
        for (int i=0;i<128 && fgets(line,sizeof(line),f);++i) {
            line[strcspn(line,"\r\n")]=0;
            char *value=strchr(line,'=');
            if (!value) continue;
            *value++=0;
            if (kind) {
                if (!strcasecmp(line,"Theme") && strlen(value)<sizeof(prefs.theme) &&
                    !strpbrk(value,"/\\:") && !strstr(value,"..")) {
                    strcpy(prefs.theme,value);
                    prefs.firstTheme=false;
                }
                for (int j=0;j<Options;++j) if (!strcasecmp(settingKeys[j],line) &&
                    value[0]>='0' && value[0]<=(j==Volume?'4':'1') && !value[1])
                    prefs.value[j]=value[0]-'0';
            } else if (!strcmp(line,"Favorite") || !strcmp(line,"Recent") || !strcmp(line,"DSMode") ||
                       !strcmp(line,"Verbose")) {
                Shelf &s=*line=='F'?favorites:*line=='D'?forcedDS:*line=='V'?verboseGames:recent;
                Path tmp;
                const char *leaf;
                if (splitLocation(value,tmp,leaf) && s.find(value)<0) s.push(value,false);
            }
        }
        fclose(f);
    }
}

// Only open the DSi mount's write gate for the lifetime of a browser
// transaction, including close, readback, renames and any rollback.
struct BrowserWrite {
#ifdef ARM9
    const bool previous=xulu_browser_writes(true);
    ~BrowserWrite() { xulu_browser_writes(previous); }
#else
    ~BrowserWrite() {}
#endif
};

static char failure[40];
const char *stateError() { return failure; }

static bool failed(const char *step,int code) {
    const char *notice=code==ENOSPC ? "Cart full. Free some space." :
        code==EROFS ? "Cart is read only." :
        !strcmp(step,"Restore backup") ? "Keep DSYSTEM backup files." :
        !strcmp(step,"Old backup") ? "Cannot rotate DSYSTEM backup." :
        code==EISDIR ? "Check DSYSTEM file names." : "Cannot save. Check DSYSTEM.";
    strcpy(failure,notice);
    return false;
}

// Serialize once per pass so the checks compare every byte, even when a
// shorter file replaces a longer one. Avoid a second library-sized buffer.
static bool records(FILE *f,bool settings,bool verify) {
    char line[pathSize+20],actual[pathSize+20];
    const int count=settings?Options+1:favorites.count+recent.count+forcedDS.count+verboseGames.count;
    for (int i=0;i<count;i++) {
        int n;
        if (settings && i<Options)
            n=snprintf(line,sizeof(line),"%s=%d\n",settingKeys[i],prefs.value[i]);
        else if (settings) n=snprintf(line,sizeof(line),"Theme=%s\n",prefs.theme);
        else if (i<favorites.count) n=snprintf(line,sizeof(line),"Favorite=%s\n",favorites.items[i]);
        else if (i<favorites.count+recent.count)
            n=snprintf(line,sizeof(line),"Recent=%s\n",recent.items[i-favorites.count]);
        else {
            int j=i-favorites.count-recent.count;
            if (j<forcedDS.count) n=snprintf(line,sizeof(line),"DSMode=%s\n",forcedDS.items[j]);
            else n=snprintf(line,sizeof(line),"Verbose=%s\n",verboseGames.items[j-forcedDS.count]);
        }
        if (n<0 || size_t(n)>=sizeof(line)) return false;
        if (verify) {
            if (fread(actual,1,n,f)!=size_t(n) || memcmp(actual,line,n)) return false;
        } else if (fwrite(line,1,n,f)!=size_t(n)) return false;
    }
    return !verify || (fgetc(f)==EOF && !ferror(f));
}

static bool matches(const char *name,bool settings) {
    FILE *f=fopen(name,"rb");
    if (!f) return false;
    bool ok=records(f,settings,true);
    return fclose(f)==0 && ok;
}

bool storeState(bool settings) {
#ifdef XULU_BANK_CHECK
    return failed("Read only",EROFS);
#endif
    BrowserWrite scope;
    if (mkdir("fat:/DSYSTEM",0777) && errno!=EEXIST) return failed("DSYSTEM",errno);
    const char *const *p=files[settings];
    FILE *f=fopen(p[1],"wb");
    if (!f) return failed("Open temp",errno);
    errno=0;
    bool ok=records(f,settings,false);
    if (fclose(f) || !ok) return failed("Write temp",errno);
    if (!matches(p[1],settings)) return failed("Verify temp",errno);
    struct stat st;
    bool original=stat(p[0],&st)==0;
    if (!original && errno!=ENOENT) return failed("Read original",errno);
    if (original) {
        if (!S_ISREG(st.st_mode)) return failed("Target",EISDIR);
        // On this libfat build remove() retries a failed unlink as rmdir,
        // masking a missing backup (ENOENT) with ENOSYS (88).
        if (stat(p[2],&st)==0) {
            if (!S_ISREG(st.st_mode)) return failed("Old backup",EISDIR);
            if (unlink(p[2])) return failed("Old backup",errno);
        } else if (errno!=ENOENT) return failed("Check backup",errno);
        if (rename(p[0],p[2])) return failed("Backup",errno);
    }
    if (rename(p[1],p[0])) {
        int code=errno;
        if (original && rename(p[2],p[0])) return failed("Restore backup",errno);
        return failed("Publish",code);
    }
    errno=0;
    if (matches(p[0],settings)) return true;
    int code=errno;
    if (rename(p[0],p[1]) || (original && rename(p[2],p[0])))
        return failed("Restore backup",errno);
    return failed("Verify final",code);
}

bool updateLibrary(Shelf &s,int removeAt,const char *path) {
    // Avoid large stack copies on the ARM9. Roll back a failed edit in RAM.
    static Shelf before;
    before=s;
    if (path) {
        if (!s.push(path,&s==&recent)) return false;
    } else s.drop(removeAt);
    if (storeState(false)) return true;
    s=before;
    return false;
}

// Commit both overrides in one verified library transaction. Appending
// and dropping by index lets us undo a failure without a large stack copy.
static void setFlag(Shelf &s,int previous,const char *path,bool enabled) {
    if (enabled && previous<0) s.push(path,false);
    if (!enabled && previous>=0) s.drop(previous);
}
const char *updateGame(const char *path,bool ds,bool verbose) {
    const int mode=forcedDS.find(path),log=verboseGames.find(path);
    if (ds==(mode>=0) && verbose==(log>=0)) return nullptr;
    if (!*path || strlen(path)>=pathSize || strpbrk(path,"\r\n")) return "Invalid game path";
    if (ds && mode<0 && forcedDS.count==16) return "DS mode list full";
    if (verbose && log<0 && verboseGames.count==16) return "Verbose list full";
    setFlag(forcedDS,mode,path,ds);
    setFlag(verboseGames,log,path,verbose);
    if (!storeState(false)) {
        setFlag(forcedDS,forcedDS.find(path),path,mode>=0);
        setFlag(verboseGames,verboseGames.find(path),path,log>=0);
        return stateError();
    }
    if (!ds && !verbose) return "Game defaults restored";
    return "Game settings saved";
}

// Keep progress in RAM while the NAND map is live. Write the launch target
// before setup, and append the trace only after a return to the browser.
static char trace[4096];
static unsigned length;
static bool recording;
static const char *logPath="fat:/DSYSTEM/XULU.LOG";
void traceStart(const char *path) {
    verboseLaunch=verboseGames.find(path)>=0;
    if (!prefs.value[Logging]) return;
    BrowserWrite scope;
    FILE *f=fopen(logPath,"wb");
    if (!f) return;
    fiprintf(f,"Launch %s\n",path);
    struct stat st;
    if (!stat(path,&st)) fiprintf(f,"Bytes %lu\n",(unsigned long)st.st_size);
    fclose(f);
    length=0;
    recording=true;
}
void traceText(const char *p,size_t n) {
    if (!recording) return;
    while (n--) trace[length++%sizeof(trace)]=*p++;
}
void traceFinish() {
    verboseLaunch=false;
    if (!recording) return;
    recording=false;
    BrowserWrite scope;
    FILE *f=fopen(logPath,"ab");
    if (!f) return;
    unsigned i=length>sizeof(trace)?length-sizeof(trace):0;
    for (;i<length;++i) {
        char c=trace[i%sizeof(trace)];
        if (c==27) { i+=3; continue; }
        fputc(c,f);
    }
    fclose(f);
}
}
