#pragma once
#include <stdint.h>
#include <string.h>
#include <strings.h>

namespace browser {
enum Option { Volume, Motion, Twelve, Touch, Resume, Chime, Logging, SaveDetails, AutoXMenu, BootVerbose, CheckGameData, SeparateDSiSaves, Options };
constexpr const char *settingKeys[]={"Volume","Motion","Clock12","Touch","Resume","Chime","Logging","SaveDetails","AutoXMenu","BootVerbose","CheckGameData","SeparateDSiSaves"};
struct Preferences {
    int value[Options]={4,1,0,1,1,1,0,0,1,0,0,0};
    char theme[96]="Default";
    bool firstTheme=true;
};
constexpr int pathSize=512;
using Path=char[pathSize];
struct Shelf {
    Path items[16];
    int count;
    int find(const char *name) const {
        for (int i=0;i<count;++i) if (!strcasecmp(name,items[i])) return i;
        return -1;
    }
    void drop(int i) {
        if (i>=0 && i<count) {
            --count;
            if (count>i) memmove(items[i],items[i+1],(count-i)*pathSize);
        }
    }
    bool push(const char *path,bool recent) {
        if (!*path || strlen(path)>=pathSize || strpbrk(path,"\r\n")) return false;
        int i=find(path);
        if (i>=0) { drop(i); if (!recent) return true; }
        else if (count==16) {
            if (!recent) return false;
            --count;
        }
        if (recent && count) memmove(items[1],items[0],count*pathSize);
        strcpy(items[recent?0:count],path);
        ++count;
        return true;
    }
};

struct TouchGesture {
    int start=-1, last=-1, armed=-1;
    bool dragged=false;
    // Negative results mean no action. A tap never confirms a drag.
    int update(bool down,int y,int active,int count,int total,int &index,bool &open) {
        if (down) {
            if (start<0) { start=last=y; dragged=false; }
            int dy=y-last;
            if (dy>=24 || dy<=-24) {
                dragged=true;
                armed=-1;
                int next=index-dy/24;
                last+=(dy/24)*24;
                if (next<0) next=0;
                if (next>=total) next=total-1;
                if (total && next!=index) { index=next; return 1; }
            }
            if (y-start>8 || start-y>8) { dragged=true; armed=-1; }
        } else if (start>=0) {
            int tap=start;
            start=-1;
            if (!dragged && tap>=18 && tap<18+count*39) {
                int row=(tap-18)/39;
                int next=index-active+row;
                open=next==armed && next==index;
                armed=open?-1:next;
                index=next;
                return 1;
            }
            armed=-1;
        }
        return -1;
    }
};
extern Preferences prefs;
extern Shelf favorites,recent,forcedDS,verboseGames;
extern bool verboseLaunch;
const char *updateGame(const char *path,bool ds,bool verbose);
bool forceDS(const char *name);
void readState();
bool storeState(bool settings);
const char *stateError();
bool updateLibrary(Shelf &s,int removeAt,const char *path=nullptr);
bool absoluteName(const char *name,Path &out);
bool splitLocation(const char *path,Path &folder,const char *&leaf);
void traceStart(const char *path);
void traceText(const char *p,size_t n);
void traceFinish();
}
