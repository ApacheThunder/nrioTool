#pragma once
#include "b7-cache.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>

// A cache belongs to this launch only if the header and metadata match.
// We deliberately keep uncertain records. Never infer unused repairs from
// cache tags: a split can need a repair without creating a cache at all.
namespace b7review {
template<class Visitor>
bool walkFiles(Visitor &visitor, bool sd, unsigned depth=0) {
    auto &path=visitor.path;
    auto poll=visitor.poll;
    if (depth>16) return visitor.stop("Folder depth limit");
    if (poll && !poll()) return visitor.stop("Scan stopped");
    const size_t base=strlen(path);
    DIR *dir=opendir(path);
    if (!dir) return (sd && errno==ENOENT) || visitor.stop("Open folder",errno);
    bool ok=true;
    while (ok) {
        errno=0;
        auto item=readdir(dir);
        if (!item) {
            if (errno) ok=visitor.stop("Read folder",errno);
            break;
        }
        const char *leaf=item->d_name;
        if (!strcmp(leaf,".") || !strcmp(leaf,"..")) continue;
        if (poll && !poll()) { ok=visitor.stop("Scan stopped"); break; }
#ifdef _DIRENT_HAVE_D_TYPE
        // Do not resolve unrelated files on the library-only path.
        // Unknown types still require stat so no subdirectory is missed.
        if (item->d_type==DT_REG && visitor.ignore(leaf)) continue;
#endif
        if (strpbrk(leaf,"/:\\")) { ok=visitor.stop("Invalid name"); break; }
        if (base+strlen(leaf)+2>sizeof path) { ok=visitor.stop("Path too long"); break; }
        strcpy(path+base,leaf);
        struct stat st;
        if (stat(path,&st)) ok=visitor.stop("Read file info",errno);
        else if (S_ISDIR(st.st_mode)) {
            if (!sd) { strcat(path,"/"); ok=walkFiles(visitor,false,depth+1); }
        } else if (S_ISREG(st.st_mode)) ok=visitor.file(leaf,st,sd);
        else ok=visitor.stop("Unknown entry type");
        path[base]=0;
    }
    if (closedir(dir) && ok) return visitor.stop("Close folder",errno);
    return ok;
}

enum State { Linked, Orphan, Unpaired, Unknown, Current, OtherCart, Stale, Missing };
struct Entry {
    char *path;
    uint32_t bytes, digest;
    State state;
    bool eligible() const { return state==Stale || state==Missing; }
    bool card() const { return !strncmp(path,"cart:/",6); }
};
struct Rom { char *path; uint32_t header, bytes, cluster; };
struct Review {
    static constexpr unsigned limit=512;
    Entry entries[limit];
    Rom roms[limit];
    unsigned count=0, games=0;
    bool complete=false;
    bool (*poll)()=nullptr;
    char path[512];
    ~Review() {
        for (unsigned i=0;i<count;i++) free(entries[i].path);
        for (unsigned i=0;i<games;i++) free(roms[i].path);
    }
    Review()=default;
    Review(const Review&)=delete;
    Review& operator=(const Review&)=delete;

    static bool stop(const char *,int=0) { return false; }
    static bool ignore(const char *) { return false; }
    static bool game(const char *ext) {
        return !strcasecmp(ext,".nds") || !strcasecmp(ext,".dsi") ||
               !strcasecmp(ext,".srl") || !strcasecmp(ext,".app");
    }
    bool file(const char *leaf, const struct stat &st, bool sd) {
        auto ext=strrchr(leaf,'.');
        if (!ext || ext==leaf) return true;
        if (!sd && game(ext)) {
            if (games==limit || st.st_size<512 || !st.st_ino || (uint64_t)st.st_size>UINT32_MAX) return false;
            uint8_t header[512];
            FILE *f=fopen(path,"rb");
            if (!f) return false;
            bool ok=fread(header,1,sizeof header,f)==sizeof header && !ferror(f);
            if (fclose(f) || !ok) return false;
            char *name=strdup(path);
            if (!name) return false;
            roms[games++]={name,b7_hash(header,sizeof header),(uint32_t)st.st_size,(uint32_t)st.st_ino};
            return true;
        }
        bool fix=!sd && (!strcasecmp(ext,".FIX") || !strcasecmp(ext,".FX2"));
        bool cache=!strcasecmp(ext,".B74") && (sd || !strncasecmp(path,"cart:/DSYSTEM/",14)) &&
                   ext-leaf==8 && strspn(leaf,"0123456789abcdefABCDEF")==8 &&
                   !strcasecmp(path+(sd?12:14),leaf);
        if (!fix && !cache) return true;
        if (count==limit || st.st_size<0) return false;
        char *name=strdup(path);
        if (!name) return false;
        entries[count++]={name,(uint32_t)st.st_size,0,Unknown};
        return true;
    }
    static bool sameStem(const char *a,const char *b) {
        size_t n=strlen(a);
        return strlen(b)==n && !strncasecmp(a,b,n-4);
    }
    State repair(const Entry &e) const {
        if (!e.bytes || e.bytes>64*16384 || e.bytes%16384) return Unknown;
        bool owner=false;
        for (unsigned i=0;i<games;i++) if (sameStem(e.path,roms[i].path)) owner=true;
        if (!owner) return Orphan;
        if (!strcasecmp(e.path+strlen(e.path)-4,".FIX")) return Linked;
        for (unsigned i=0;i<count;i++) {
            auto name=entries[i].path;
            if (sameStem(e.path,name) && !strcasecmp(name+strlen(name)-4,".FIX")) return Linked;
        }
        return Unpaired;
    }
    State classify(Entry &e,const b7_cache *c) const {
        const auto &k=c->key;
        if (k.magic!=B7_MAGIC || !k.bytes || k.bytes>B7_MAX_BYTES || !k.cluster ||
            k.chunks!=(k.bytes+16383)/16384 || sizeof(*c)+k.chunks*4!=e.bytes ||
            k.fix_count>128 || c->checksum!=b7_checksum(c,k.chunks)) return Unknown;
        char leaf[16];
        snprintf(leaf,sizeof leaf,"%08lX.B74",(unsigned long)k.header);
        if (strcasecmp(strrchr(e.path,'/')+1,leaf)) return Unknown;
        bool found=false;
        for (unsigned i=0;i<games;i++) {
            const auto &r=roms[i];
            if (k.header!=r.header) continue;
            if (k.bytes==r.bytes && k.cluster==r.cluster) return Current;
            found=true;
        }
        if (!found && (!e.card() || !games)) return OtherCart;
        return found ? Stale : Missing;
    }
    bool scan(bool (*progress)()) {
        if (complete || count || games) return false;
        poll=progress;
        strcpy(path,"cart:/");
        if (!walkFiles(*this,false)) return false;
        strcpy(path,"sd:/_xulub7/");
        if (!walkFiles(*this,true)) return false;
        for (unsigned i=0;i<count;i++) {
            if (poll && !poll()) return false;
            auto &e=entries[i];
            if (strcasecmp(e.path+strlen(e.path)-4,".B74")) { e.state=repair(e); continue; }
            if (e.bytes<sizeof(b7_cache)+4 || e.bytes>sizeof(b7_cache)+B7_MAX_TAGS*sizeof(uint32_t)) continue;
            auto *c=(b7_cache *)malloc(e.bytes);
            if (!c) return false;
            FILE *f=fopen(e.path,"rb");
            bool ok=f && fread(c,1,e.bytes,f)==e.bytes && fgetc(f)==EOF && !ferror(f);
            if (f && fclose(f)) ok=false;
            if (ok) { e.digest=b7_hash(c,e.bytes); e.state=classify(e,c); }
            free(c);
            if (!ok) return false;
        }
        complete=true;
        return true;
    }
    // Called only on an independent second scan after explicit confirmation.
    bool park(const Entry &prior) {
        if (!complete || !prior.eligible()) return false;
        for (unsigned i=0;i<count;i++) {
            const auto &e=entries[i];
            if (strcmp(prior.path,e.path) || prior.state!=e.state || prior.bytes!=e.bytes ||
                prior.digest!=e.digest || strcasecmp(e.path+strlen(e.path)-4,".B74")) continue;
            strcpy(path,e.path);
            strcpy(path+strlen(path)-4,".B7K");
            struct stat st;
            if (!stat(path,&st) || errno!=ENOENT || (poll && !poll())) return false;
            auto *buf=(uint8_t*)malloc(e.bytes);
            if (!buf) return false;
            complete=false;
            if (rename(e.path,path)) { free(buf); return false; }
            FILE *f=fopen(path,"rb");
            bool ok=f && fread(buf,1,e.bytes,f)==e.bytes && fgetc(f)==EOF && !ferror(f) &&
                    b7_hash(buf,e.bytes)==e.digest;
            if (f && fclose(f)) ok=false;
            free(buf);
            return ok;
        }
        return false;
    }
};
}
