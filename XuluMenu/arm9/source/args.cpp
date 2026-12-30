/*-----------------------------------------------------------------
 Copyright (C) 2005 - 2017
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

#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <limits.h>
#include <stdio.h>
#include <string>
#include <string.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include "args.h"

using namespace std;

static const string NDS_EXT = ".nds";
static const string SRL_EXT = ".srl";
static const string DSI_EXT = ".dsi";
static const string ARG_EXT = ".argv";
static const string EXT_EXT = ".ext";
// Extension handlers live on the same device as the selected files.
static const char EXT_DIR[] = "fat:/nds";
static const char *gbaRunners[] = {
    "fat:/_gba/GBARunner3.nds", "fat:/nds/GBARunner3.nds", "fat:/GBARunner3.nds",
    "fat:/nds/GBARunner2.nds", "fat:/GBARunner2.nds"
};

static bool ends(const string& s, const string& suffix) {
    return s.size()>=suffix.size() && !strcasecmp(s.c_str()+s.size()-suffix.size(),suffix.c_str());
}

bool argsExecutable(const string& s) {
    return ends(s,NDS_EXT) || ends(s,SRL_EXT) || ends(s,DSI_EXT);
}

static const char *defaultGbaRunner() {
    struct stat st;
    for (const char *path:gbaRunners)
        if (!stat(path,&st) && S_ISREG(st.st_mode)) return path;
    return nullptr;
}

// One common parser for banner preview and launch. Preserve quoted spaces
// and '#' characters. Never truncate an argument to fit the handoff buffer.
static bool parse(const string& path,vector<string>& args) {
    FILE *file=fopen(path.c_str(),"rb");
    if (!file) return false;
    vector<char> input(4097);
    size_t n=fread(input.data(),1,input.size(),file);
    bool ok=n<input.size() && !ferror(file);
    if (fclose(file) || !ok) return false;
    bool quoted=false,comment=false;
    string token;
    for (size_t i=0;i<=n;i++) {
        char c=i==n?'\n':input[i];
        if (!c) return false;
        if (c=='\n' || c=='\r') {
            if (quoted) return false;
            comment=false;
        }
        if (comment) continue;
        if (c=='"') { quoted=!quoted; continue; }
        if (!quoted && c=='#') comment=true;
        if (!quoted && (comment || strchr(" \t\r\n",c))) {
            if (!token.empty()) {
                args.push_back(token);
                token.clear();
            }
        } else token+=c;
    }
    return !args.empty();
}

static bool absolute(const string& name,const char *base,string& out) {
    if (name.empty()) return false;
    if (name[0]=='/' || !strncasecmp(name.c_str(),"fat:/",5)) {
        out=name;
        return true;
    }
    if (name.find(':')!=string::npos) return false;
    if (base) out=base;
    else {
        vector<char> cwd(PATH_MAX);
        if (!getcwd(cwd.data(),cwd.size()) || !cwd[0]) return false;
        out=cwd.data();
    }
    if (out.back()!='/') out+='/';
    out+=name;
    return true;
}

static bool gbaHandler(vector<string>& args) {
    const char *config="fat:/nds/gba.ext";
    if (access(config,F_OK)==0) return parse(config,args);
    if (errno!=ENOENT) return false;
    const char *runner=defaultGbaRunner();
    if (!runner) return false;
    args.push_back(runner);
    return true;
}

static bool validArguments(const vector<string>& args) {
    size_t remaining=512;
    for (const auto& arg:args) {
        if (arg.size()>=remaining) return false;
        remaining-=arg.size()+1;
    }
    return !args.empty() && argsExecutable(args.front());
}

static bool handlerPath(vector<string>& args) {
    string path;
    if (!absolute(args.front(),EXT_DIR,path)) return false;
    args.front()=path[0]=='/' ? "fat:"+path : path;
    return true;
}

bool argsGbaShortcut(vector<string>& args) {
    args.clear();
    const char *shortcut="fat:/nds/gba.argv";
    if (access(shortcut,F_OK)==0) {
        if (!parse(shortcut,args)) return false;
    } else if (errno!=ENOENT || !gbaHandler(args)) return false;
    return handlerPath(args) && validArguments(args);
}

bool argsFillArray(const string& file,vector<string>& args) {
    args.clear();
    string path;
    if (argsExecutable(file)) {
        if (!absolute(file,nullptr,path)) return false;
        args.push_back(path);
    } else if (ends(file,ARG_EXT)) {
        if (!parse(file,args) || !absolute(args.front(),nullptr,path)) return false;
        args.front()=path;
    } else {
        size_t dot=file.find_last_of("./:");
        if (dot==string::npos || file[dot]!='.' || dot+1==file.size()) return false;
        string ext=file.substr(dot+1);
        for (auto &c:ext) if (c>='A' && c<='Z') c+='a'-'A';
        string config=string(EXT_DIR)+"/"+ext+EXT_EXT;
        if (!(ext=="gba" ? gbaHandler(args) : parse(config,args)) || !handlerPath(args))
            return false;
        if (!absolute(file,nullptr,path)) return false;
        args.push_back(path);
    }
    return validArguments(args);
}

bool argsNdsPath(const string& file,string& path) {
    if (argsExecutable(file)) { path=file; return true; }
    vector<string> args;
    if (!argsFillArray(file,args)) return false;
    path=args.front();
    return true;
}

vector<string> argsGetExtensionList() {
    vector<string> extensions={NDS_EXT,SRL_EXT,DSI_EXT,ARG_EXT};
    bool gba=false;
    DIR *dir=opendir(EXT_DIR);
    if (dir) {
        while (auto *item=readdir(dir)) {
            string name=item->d_name;
            if (item->d_type==DT_DIR || name.empty() || name.front()=='.' || !ends(name,EXT_EXT)) continue;
            string ext="."+name.substr(0,name.size()-EXT_EXT.size());
            if (!strcasecmp(ext.c_str(),".gba")) gba=true;
            extensions.push_back(ext);
        }
        closedir(dir);
    }
    if (!gba && defaultGbaRunner()) extensions.push_back(".gba");
    return extensions;
}
