#pragma once
#include "../../XuluMenu/arm9/source/browser-state.h"
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

// Use the explicit N-Card mount, never the current drive (often the DSi SD).
// Keep unknown keys, comments, theme and line endings intact.
struct XuluConfig {
    static constexpr const char *live="cart:/DSYSTEM/XULU.INI";
    static constexpr const char *backup="cart:/DSYSTEM/XULU.CBK";
    static constexpr const char *temp="cart:/DSYSTEM/XULU.CNW";
    browser::Preferences prefs;
    char text[4096];
    size_t size;
    bool original;

    bool load() {
        prefs={};
        size=0;
        FILE *f=fopen(live,"rb");
        original=f!=nullptr;
        if (!f && errno==ENOENT) f=fopen(backup,"rb");
        if (!f) return errno==ENOENT;
        size=fread(text,1,sizeof(text),f);
        bool ok=feof(f) && !ferror(f) && !memchr(text,0,size);
        return !fclose(f) && ok && parse(false);
    }

    bool parse(bool update) {
        using namespace browser;
        bool found[Options]={};
        unsigned lines=0;
        for (size_t start=0;start<size;) {
            size_t end=start;
            while (end<size && text[end]!='\n') ++end;
            if (++lines>128 || end-start>529) return false;
            size_t len=end-start;
            const char *line=text+start;
            if (len && line[len-1]=='\r') --len;
            for (int i=0;i<Options;++i) {
                size_t n=strlen(settingKeys[i]);
                if (len<=n || line[n]!='=' || strncasecmp(line,settingKeys[i],n)) continue;
                if (len!=n+2 || line[n+1]<'0' || line[n+1]>(i==Volume?'4':'1')) return false;
                found[i]=true;
                if (update) text[start+n+1]='0'+prefs.value[i];
                else prefs.value[i]=line[n+1]-'0';
            }
            start=end+1;
        }
        if (!update) return true;
        for (int i=0;i<Options;++i) if (!found[i]) {
            if (++lines>128) return false;
            int n=snprintf(text+size,sizeof(text)-size,"%s%s=%d\n",
                           size && text[size-1]!='\n'?"\n":"",settingKeys[i],prefs.value[i]);
            if (n<0 || size_t(n)>=sizeof(text)-size) return false;
            size+=n;
        }
        return true;
    }

    bool matches(const char *path) const {
        FILE *f=fopen(path,"rb");
        if (!f) return false;
        size_t i=0;
        while (i<size && fgetc(f)==(unsigned char)text[i]) ++i;
        bool ok=i==size && fgetc(f)==EOF && !ferror(f);
        return !fclose(f) && ok;
    }

    const char *save() {
        if (!parse(true)) return "Settings file too long.";
        if (mkdir("cart:/DSYSTEM",0777) && errno!=EEXIST) return "Cannot create DSYSTEM.";
        struct stat st;
        if (!stat(live,&st)) {
            if (!original || !S_ISREG(st.st_mode)) return "Check XULU.INI.";
        } else if (original || errno!=ENOENT) return "Cannot check XULU.INI.";
        FILE *f=fopen(temp,"wb");
        if (!f) return "Cannot stage settings.";
        bool ok=fwrite(text,1,size,f)==size;
        if (fclose(f) || !ok || !matches(temp)) return "Staging check failed.";
        if (original) {
            if (!stat(backup,&st)) {
                if (!S_ISREG(st.st_mode) || unlink(backup)) return "Check XULU.CBK.";
            } else if (errno!=ENOENT) return "Cannot check backup.";
            if (rename(live,backup)) return "Cannot back up settings.";
        }
        if (!rename(temp,live)) {
            if (matches(live)) { original=true; return nullptr; }
            if (rename(live,temp)) return "Check INI and backup.";
        }
        if (original && rename(backup,live)) return "Restore XULU.CBK.";
        return "Settings update failed.";
    }
};
