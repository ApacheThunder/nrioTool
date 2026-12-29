#pragma once
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "twl-launch.h"
#include "../../dual/profiles.h"
extern "C" {
#include "native/save-record.h"
}
#include "native/city-integrity.h"
#include "native/diamond-integrity.h"
#include "native/bw-profile.h"
#include "native/bw-integrity.h"

namespace saves {
constexpr const char *base="fat:/DSYSTEM/BACKUPS";
constexpr const char *journal="fat:/dsystem/lastsave.sdb";
constexpr unsigned limit=1024*1024;
struct WriteScope {
#ifdef ARM9
    bool previous=xulu_browser_writes(true);
    ~WriteScope() { xulu_browser_writes(previous); }
#else
    ~WriteScope() {}
#endif
};

inline uint32_t checksum(const void *data,size_t bytes,uint32_t crc=0xffffffffu) {
    const auto *p=static_cast<const uint8_t *>(data);
    while (bytes--) {
        crc^=*p++;
        for (int i=0;i<8;i++) crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    return crc;
}

inline bool absent(const char *path) {
    struct stat st;
    return stat(path,&st)!=0 && errno==ENOENT;
}

inline bool directory(const char *path) {
    struct stat st;
    if (!stat(path,&st)) return S_ISDIR(st.st_mode);
    return errno==ENOENT && !mkdir(path,0777);
}

inline bool idle() {
    if (!absent("fat:/dsystem/lastsave.sdb.xulu-old") ||
        !absent("fat:/dsystem/lastsave.sdb.xulu-new")) return false;
    struct stat st;
    if (stat(journal,&st)) return errno==ENOENT;
    if (!S_ISREG(st.st_mode) || (st.st_size!=0 && st.st_size!=512)) return false;
    FILE *f=fopen(journal,"rb");
    if (!f) return false;
    long n=0;
    int ch;
    while (n<=512 && (ch=fgetc(f))==0) ++n;
    bool ok=n==st.st_size && feof(f) && !ferror(f);
    return !fclose(f) && ok;
}

struct Image {
    uint8_t *data=nullptr;
    size_t size=0;
    Image()=default;
    Image(const Image&)=delete;
    ~Image(){ free(data); }
    bool matches(const char *path) const {
        FILE *f=fopen(path,"rb");
        if (!f) return false;
        uint8_t buf[512];
        bool ok=true;
        for (size_t pos=0;pos<size && ok;pos+=sizeof buf) {
            size_t n=size-pos<sizeof buf?size-pos:sizeof buf;
            ok=fread(buf,1,n,f)==n && !memcmp(data+pos,buf,n);
        }
        ok=ok && fgetc(f)==EOF && !ferror(f);
        return !fclose(f) && ok;
    }
    bool load(const char *path) {
        struct stat st;
        if (data || stat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 ||
            (uint64_t)st.st_size>limit) return false;
        size=st.st_size;
        data=(uint8_t *)malloc(size);
        if (!data) return false;
        FILE *f=fopen(path,"rb");
        if (!f) return false;
        bool ok=fread(data,1,size,f)==size && !ferror(f);
        return !fclose(f) && ok && matches(path);
    }
    bool create(const char *path) const {
        int fd=open(path,O_WRONLY|O_CREAT|O_EXCL,0666);
        if (fd<0) return false;
        bool ok=true;
        for (size_t at=0;ok && at<size;at+=32768) {
            size_t n=size-at>32768?32768:size-at;
            ok=write(fd,data+at,n)==(ssize_t)n;
        }
        if (ok) ok=!fsync(fd);
        if (close(fd) || !ok || !matches(path)) {
            unlink(path); // Only the file created by this call.
            return false;
        }
        return true;
    }
};

// The leaf stores the console time, a collision counter and a checksum.
// Bind it to the game, revision, mode and save path, even if copied elsewhere.
struct Item {
    char leaf[32];
    uint32_t bytes;
    void label(char (&line)[32]) const {
        snprintf(line,sizeof line,"%.4s-%.2s-%.2s %.2s:%.2s:%.2s #%.2s",
                 leaf,leaf+4,leaf+6,leaf+9,leaf+11,leaf+13,leaf+16);
    }
};
inline bool validLeaf(const char *s) {
    if (strlen(s)!=31 || strcasecmp(s+27,".sav")) return false;
    for (int i=0;i<27;i++) {
        if (i==8 || i==15 || i==18) { if (s[i]!='-') return false; }
        else if ((s[i]<'0'||s[i]>'9') && (i<19 || !strchr("abcdefABCDEF",s[i]))) return false;
    }
    return true;
}
struct Library {
    char live[260],old[280],stage[280],folder[96],code[5];
    uint32_t identity;
    bool banked, nativeBW, shared;
    char restoreNote[280];
    bool init(const char *rom,const uint8_t *header,bool enhanced,unsigned selector,bool share=false) {
        shared=share && header[18]==2;
        if (shared) enhanced=false;
        nativeBW=(enhanced || shared) && selector==4 && bw_title(header+12);
        if (enhanced && selector==4) {
            struct stat st;
            uint32_t id=(uint32_t)header[12]|((uint32_t)header[13]<<8)|
                        ((uint32_t)header[14]<<16)|((uint32_t)header[15]<<24);
            const unsigned maxBytes=header[18]==2 && dual_lookup(id)?0x20000000:0x10000000;
            if (stat(rom,&st) || !S_ISREG(st.st_mode) || st.st_size<0 || (uint64_t)st.st_size>maxBytes ||
                (nativeBW && !bw_supported(rom,header+12,header[30],st.st_size))) return false;
        }
        if (!selector || selector>4 ||
            (header[18]!=0 && header[18]!=2 && !(header[18]==3 && enhanced && selector==4)) ||
            (enhanced && header[18]==0)) return false;
        for (int i=0;i<4;i++) {
            char c=header[12+i];
            if (!((c>='A'&&c<='Z')||(c>='0'&&c<='9'))) return false;
            code[i]=c;
        }
        code[4]=0;
        banked=selector==4;
        memcpy(live,"fat:",4);
        if (!xulu_stock_save_path(rom,live+4)) return false;
        size_t n=strlen(live);
        if (enhanced) {
            if (n+4>=sizeof live) return false;
            strcpy(live+n-4,".dsi.SAV");
        }
        if (strlen(strrchr(live,'/')+1)+9>255) return false;
        snprintf(restoreNote,sizeof restoreNote,"%s.xulu-restore",live);
        snprintf(old,sizeof old,"%s.xulu-old",live);
        snprintf(stage,sizeof stage,"%s.xulu-new",live);
        identity=checksum(live,strlen(live),checksum(header,0x160));
        snprintf(folder,sizeof folder,"%s/%s-%u-%s-%08lX",base,code,header[30],
                 enhanced?"DSI":"DS",(unsigned long)~identity);
        return true;
    }
    bool clean() const { return idle() && absent(old) && absent(stage); }
    bool acceptable(const Image &im) const {
        if (banked && im.size!=524288) return false;
        if (nativeBW) return bw_named_save(im.data,(const uint8_t*)code);
        if (banked && !strcmp(code,"ADAE")) {
            diamond_slot slots[2]{};
            return diamond_valid(im.data,slots);
        }
        if (banked && !strcmp(code,"YC2P")) return city_valid(im.data);
        return true;
    }
    // Keep a page of newest entries in memory, regardless of folder size.
    int list(Item *items,int capacity) const {
        DIR *dir=opendir(folder);
        if (!dir) return errno==ENOENT?0:-1;
        int count=0;
        for (;;) {
            errno=0;
            auto *entry=readdir(dir);
            if (!entry) { if (errno) count=-1; break; }
            if (!validLeaf(entry->d_name)) continue;
            int at=0;
            while (at<count && strcasecmp(items[at].leaf,entry->d_name)>0) ++at;
            if (at>=capacity) continue;
            char path[144];
            snprintf(path,sizeof path,"%s/%.31s",folder,entry->d_name);
            struct stat st;
            if (stat(path,&st)) {count=-1;break;}
            if (!S_ISREG(st.st_mode) || st.st_size<=0 || (uint64_t)st.st_size>limit) continue;
            if (count<capacity) ++count;
            memmove(items+at+1,items+at,(count-at-1)*sizeof(Item));
            strcpy(items[at].leaf,entry->d_name);
            items[at].bytes=st.st_size;
        }
        return closedir(dir)?-1:count;
    }
    bool archive(const Image &image,time_t now,char *savedPath=nullptr) const {
        struct tm t;
        if (!gmtime_r(&now,&t) || t.tm_year<100 || t.tm_year>199 ||
            !directory("fat:/DSYSTEM") || !directory(base) || !directory(folder)) return false;
        char stamp[24];
        if (strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",&t)!=15) return false;
        uint32_t crc=~checksum(image.data,image.size,identity);
        // Allocate the counter independently of the checksum so different
        // images from the same second retain a definite order.
        DIR *dir=opendir(folder);
        if (!dir) return false;
        unsigned seq=0;
        for (;;) {
            errno=0;
            auto *e=readdir(dir);
            if (!e) { if (errno) seq=100; break; }
            if (validLeaf(e->d_name) && !strncmp(stamp,e->d_name,15)) {
                unsigned n=10*(e->d_name[16]-'0')+(e->d_name[17]-'0');
                if (n>=seq) seq=n+1;
            }
        }
        if (closedir(dir) || seq>=100) return false;
        char path[144];
        snprintf(path,sizeof path,"%s/%.15s-%02u-%08lX.SAV",folder,stamp,seq,(unsigned long)crc);
        if (!image.create(path)) return false;
        if (savedPath) strcpy(savedPath,path);
        return true;
    }
    const char *backup(time_t now) const {
        if (!clean()) return "Pending save or recovery files";
        Image image;
        if (!image.load(live)) return "Cannot read current save";
        if (!acceptable(image)) return "Save validation failed";
        WriteScope scope;
        if (!clean() || !archive(image,now)) return "Backup failed";
        return nullptr;
    }
    const char *restore(const Item &item,time_t now) const {
        if (!clean()) return "Pending save or recovery files";
        if (!validLeaf(item.leaf)) return "Invalid backup name";
        char path[144];
        snprintf(path,sizeof path,"%s/%s",folder,item.leaf);
        Image next,prior;
        if (!next.load(path) || next.size!=item.bytes || !acceptable(next) ||
            (uint32_t)strtoul(item.leaf+19,nullptr,16)!=~checksum(next.data,next.size,identity))
            return "Backup verification failed";
        struct stat st;
        bool exists=!stat(live,&st);
        if (!exists && errno!=ENOENT) return "Cannot check current save";
        if (exists) {
            if (!prior.load(live)) return "Cannot preserve current save";
            if (prior.size==next.size && !memcmp(prior.data,next.data,next.size)) return "Already current";
        }
        if (nativeBW) {
            if (!absent(restoreNote)) return "Launch DSi before restoring";
            Image ds;
            char original[sizeof live];
            strcpy(original,live);
            if (!shared) strcpy(original+strlen(original)-8,".SAV");
            if (!ds.load(original) || ds.size!=BW_SIZE || !bw_named_save(ds.data,(const uint8_t*)code) ||
                !irai_same_trainer(ds.data,next.data)) return "Check DS save and trainer";
        }
        WriteScope scope;
        if (!clean()) return "Save state changed";
        irai_restore_note note{};
        if (exists && !archive(prior,now,nativeBW?note.archive:nullptr))
            return "Safety backup failed";
        if (!next.create(stage)) return "Staging failed";
        if (!idle() || !absent(old) || (exists?!prior.matches(live):!absent(live))) {
            unlink(stage);
            return "Save state changed";
        }
        // Keep the exception only until the next DSi launch. An old note
        // alone can never authorize a different save or a different bank.
        if (nativeBW && exists) {
            note.magic=0x31524958;
            note.selected=irai_image_tag(next.data);
            Image receipt;
            receipt.size=sizeof(note);
            receipt.data=(uint8_t *)malloc(receipt.size);
            if (receipt.data) memcpy(receipt.data,&note,receipt.size);
            if (!receipt.data || !irai_note_valid(&note,(const uint8_t*)code,shared) || !receipt.create(restoreNote)) {
                unlink(stage);
                return "Cannot record restore";
            }
        }
        if (exists && rename(live,old)) { unlink(stage); return "Cannot retain original"; }
        bool published=absent(live) && !rename(stage,live);
        if (published && next.matches(live)) {
            if (exists && (!prior.matches(old) || unlink(old))) return "Restored. Check old copy";
            return nullptr;
        }
        if (published && (!absent(stage) || rename(live,stage))) return "Check save and .xulu-old";
        if (exists && (!absent(live) || rename(old,live) || !prior.matches(live)))
            return "Check .xulu-old and backups";
        unlink(stage);
        return exists?"Failed. Original restored":"Restore failed";
    }
};
}
