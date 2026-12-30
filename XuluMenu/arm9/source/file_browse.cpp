/*-----------------------------------------------------------------
 Copyright (C) 2005 - 2017
	Michael "Chishm" Chisholm
	Dave "WinterMute" Murphy
	Claudio "sverx"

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

#include "file_browse.h"
#include <vector>
#include <algorithm>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <dirent.h>

#include <nds.h>

#include "iconTitle.h"
#include "ui-font.h"
#include "menu-audio.h"

#include "browser-art.h"

using namespace std;

struct DirEntry { string name; uint32_t bytes; bool isDirectory; };

bool nameEndsWith (const string& name, const vector<string>& extensionList) {
	if (name.size() == 0) return false;
	if (name.front() == '.') return false;
	if (extensionList.size() == 0) return true;
	for (int i = 0; i < (int)extensionList.size(); i++) {
		const string ext = extensionList.at(i);
		if (name.size() >= ext.size() &&
		    strcasecmp(name.c_str() + name.size() - ext.size(), ext.c_str()) == 0) return true;
	}
	return false;
}

bool dirEntryPredicate (const DirEntry& lhs, const DirEntry& rhs) {
	if (!lhs.isDirectory && rhs.isDirectory)return false;
	if (lhs.isDirectory && !rhs.isDirectory)return true;
	return strcasecmp(lhs.name.c_str(), rhs.name.c_str()) < 0;
}

// Open the target before discarding the current list. If the cart refuses
// either operation the displayed entries still belong to the working folder.
static bool getDirectoryContents(vector<DirEntry>& files,const vector<string>& extensions,
                                 const char *folder=nullptr) {
    DIR *dir=opendir(folder?folder:".");
    if (!dir) return false;
    if (folder && chdir(folder)) {
        closedir(dir);
        return false;
    }
    files.clear();
    while (dirent *entry=readdir(dir)) {
        struct stat st;
        if (stat(entry->d_name,&st)) continue;
        DirEntry item{entry->d_name,uint32_t(st.st_size),bool(S_ISDIR(st.st_mode))};
        if (item.name!="." && (item.isDirectory || nameEndsWith(item.name,extensions)))
            files.push_back(item);
    }
    closedir(dir);
    sort(files.begin(),files.end(),dirEntryPredicate);
    return true;
}

namespace {
using namespace browser;
// Names rather than indices keep selection stable after a directory changes.
struct Location { Path folder,leaf; };
static Location positions[12];
static unsigned writeSlot;
static void remember(const char *name) {
    Path cwd;
    if (!getcwd(cwd,sizeof(cwd)) || strlen(name)>=pathSize) return;
    Location *slot=nullptr;
    for (auto &item:positions) if (!strcasecmp(cwd,item.folder)) slot=&item;
    if (!slot) slot=positions+writeSlot++%12;
    strcpy(slot->folder,cwd);
    strcpy(slot->leaf,name);
}
static int restore(const vector<DirEntry>& files,const char *name=nullptr) {
    Path cwd;
    if (!name && getcwd(cwd,sizeof(cwd)))
        for (auto &p:positions) if (!strcasecmp(cwd,p.folder)) name=p.leaf;
    if (name) for (unsigned i=0;i<files.size();++i)
        if (!strcasecmp(files[i].name.c_str(),name)) return i;
    return 0;
}
static bool locate(const char *path,string &name,vector<DirEntry> &files,
                   const vector<string> &extensions) {
    Path folder;
    struct stat st;
    const char *leaf;
    if (!splitLocation(path,folder,leaf) || stat(path,&st) ||
        !S_ISREG(st.st_mode) || !getDirectoryContents(files,extensions,folder)) return false;
    name=leaf;
    return true;
}
}

string browseForFile(const vector<string>& extensionList, string& selected, bool *dsOnce, bool *gba) {
    if (gba) *gba=false;
    if (dsOnce) *dsOnce=false;
    using namespace browser;
    traceFinish();
    static bool first=true;
    vector<DirEntry> files;
    const char *notice=nullptr;
    constexpr const char *folderError="Unable to open directory";
    bool resumed=first && prefs.value[Resume] && recent.count &&
        locate(recent.items[0],selected,files,extensionList);
    first=false;
    if (!resumed && !getDirectoryContents(files,extensionList)) notice=folderError;
    int current=restore(files,selected.c_str()),page=-1;
    const char *names[rows]={};
    bool dirs[rows]={};
    bool graphics=browserInit();
    TouchGesture gesture;
    while (true) {
        int n=files.size(), start=current-current%rows;
        int count=min(rows,n-start);
        const bool slide=page>=0;
        if (page!=start) {
            page=start;
            for (int i=0;i<count;++i) {
                names[i]=files[start+i].name.c_str();
                dirs[i]=files[start+i].isDirectory;
            }
            if (graphics) browserPage(count,names,dirs);
        }
        unsigned textFrames=0;
        if (graphics) browserShow(current,n,names,n?files[current].bytes:0,slide,notice);
        else {
            ui::clearConsole();
            puts("Low memory - text view");
            for (int i=0;i<count;++i)
                iprintf("%c %.28s\n",i==current-start?'>':' ',names[i]);
            if (notice) { puts(notice); textFrames=150; }
        }
        notice=nullptr;
        int pressed, pendingDirection=0;
        do {
            bool settled=true;
            if (graphics) settled=browserFrame();
            else {
                swiWaitForVBlank();
                if (textFrames && !--textFrames) { pressed=0; break; }
            }
            scanKeys();
            // Keep at most the newest tap. Do not start a second D-pad
            // move until the last frame of this one reached the displays.
            int arrows=keysDownRepeat()&(KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT);
            if (arrows) pendingDirection=arrows;
            pressed=keysDown()&(KEY_A|KEY_B);
#ifndef XULU_BANK_CHECK
            pressed|=keysDown()&(KEY_START|KEY_SELECT|KEY_Y);
            if (graphics) pressed|=keysDown()&KEY_R;
            if (graphics) pressed|=keysDown()&KEY_X;
#endif
            if (!pressed && settled) pressed=pendingDirection;
            if (pressed || pendingDirection) gesture=TouchGesture{};
            else if (graphics && prefs.value[Touch]) {
                touchPosition pen={};
                bool down=keysHeld()&KEY_TOUCH;
                if (down) touchRead(&pen);
                bool open=false;
                if (gesture.update(down,pen.py,current-start,count,n,current,open)>0)
                    pressed=open?KEY_A:KEY_TOUCH;
            }
            // A tap, action button or menu shortcut can arrive mid-slide.
            // Retain that action and present the landing frame first.
            while (pressed && !settled) settled=browserFrame();
        } while (!pressed);
        if (!pressed) continue;
        if (pressed&KEY_TOUCH) { menuCue(MENU_SELECT); continue; }
        if (graphics && (pressed&KEY_START)) {
            browserSettings();
            continue;
        }
        if (graphics && (pressed&KEY_SELECT)) {
            Path path;
            if (browserLibrary(path,gba)) {
                if (n) remember(files[current].name.c_str());
                if (locate(path,selected,files,extensionList)) {
                    current=restore(files,selected.c_str());
                    page=-1;
                } else { notice=folderError; menuCue(MENU_ERROR); }
            } else if (gba && *gba) {
                if (n) remember(files[current].name.c_str());
                browserClose();
                menuCue(MENU_LAUNCH);
                return {};
            }
            continue;
        }
#ifndef XULU_BANK_CHECK
        if (pressed==KEY_R) {
            notice=(!n || files[current].isDirectory)?"Select a retail game":
                browserSaves(files[current].name.c_str());
            page=-1;
            continue;
        }
#endif
        if ((pressed&KEY_X) && !(pressed&KEY_B)) {
            notice=(!n || files[current].isDirectory)?"Select a retail game":
                browserLaunchMode(files[current].name.c_str());
            page=-1;
            continue;
        }
        if (pressed&KEY_Y) {
            Path path;
            if (!n || files[current].isDirectory) notice="Select a file to favorite";
            else if (!absoluteName(files[current].name.c_str(),path)) notice="File path too long";
            else if (favorites.count==16 && favorites.find(path)<0) notice="Favorites full";
            else if (!updateLibrary(favorites,-1,path)) notice=stateError();
            menuCue(notice?MENU_ERROR:MENU_SELECT);
            continue;
        }
        if (pressed&KEY_B) {
            if (n) remember(files[current].name.c_str());
            if (!getDirectoryContents(files,extensionList,"..")) { notice=folderError; menuCue(MENU_ERROR); continue; }
            menuCue(MENU_BACK);
        } else if ((pressed&KEY_A) && !n) {
            if (!getDirectoryContents(files,extensionList)) {
                notice=folderError;
                menuCue(MENU_ERROR);
                continue;
            }
        } else if (pressed&KEY_A) {
            const DirEntry &entry=files[current];
            if (!entry.isDirectory) {
#ifndef XULU_BANK_CHECK
                if (!browserLaunchReview(entry.name.c_str(),dsOnce,graphics)) {
                    page=-1;
                    continue;
                }
#endif
                if (graphics) browserClose();
                menuCue(MENU_LAUNCH);
                selected=entry.name;
                if (!graphics) ui::clearConsole();
#ifndef XULU_BANK_CHECK
                Path path;
                if (absoluteName(selected.c_str(),path)) {
                    if (recent.find(path)!=0 && !updateLibrary(recent,-1,path))
                        menuCue(MENU_ERROR);
                    traceStart(path);
                }
#endif
                return selected;
            }
            remember(entry.name.c_str());
            if (!getDirectoryContents(files,extensionList,entry.name.c_str())) { notice=folderError; menuCue(MENU_ERROR); continue; }
            menuCue(MENU_SELECT);
        } else {
            if (!n) menuCue(MENU_ERROR);
            else {
                menuCue(MENU_SELECT);
                if (pressed&KEY_UP) current=current?current-1:n-1;
                else if (pressed&KEY_DOWN) current=(current+1)%n;
                else if (pressed&KEY_LEFT)
                    current=start?current-rows:min(n-1,(n-1)/rows*rows+current);
                else if (pressed&KEY_RIGHT)
                    current=start+rows<n?min(n-1,current+rows):current%rows;
            }
            continue;
        }
        current=restore(files);
        page=-1;
    }
}
