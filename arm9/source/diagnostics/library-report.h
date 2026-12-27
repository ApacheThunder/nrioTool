#pragma once
#include "../file-browser/b7-review.h"
#include "rom-content.h"
#include <fcntl.h>
#include <unistd.h>
extern "C" {
#include "../recovery_nand/recovery.h"
}

// Keep only retail IDs and per-title selector evidence. Do not export
// filenames, save contents, bank addresses or any part of a ROM image.
namespace library {
struct Report {
    char path[512]="cart:/";
    bool (*poll)()=nullptr;
    static constexpr unsigned limit=512;
    char text[384+limit*80]="code,revision,unit,header_crc,cart_first,marker_4mb,arm9i,arm7i,ntr,db_conflict,marker_problem\n";
    size_t used=strlen(text);
    unsigned incomplete=0, conflicts=0, games=0, skipped=0, unreadable=0, recovered=0;
    uint32_t firstCluster=0;
    int firstError=0;
    char firstLeaf[64]={};
    uint8_t *db=nullptr;
    size_t bytes=0;
    ~Report() { free(db); }
    Report()=default;
    Report(const Report&)=delete;
    Report& operator=(const Report&)=delete;

    const char *problem=nullptr;
    int error=0;
    bool stop(const char *what,int code=0) {
        problem=what;
        error=code;
        return false;
    }
    static bool ignore(const char *name) {
        const char *dot=strrchr(name,'.');
        return !dot || strcasecmp(dot,".nds");
    }

    bool loadDatabase() {
        const char *name="cart:/DSYSTEM/savetype.sdb";
        struct stat st;
        if (stat(name,&st)) return errno==ENOENT || stop("Check SAVETYPE.SDB",errno);
        if (!S_ISREG(st.st_mode) || st.st_size<=0 || st.st_size>262144 || st.st_size%8)
            return stop("Invalid SAVETYPE.SDB size");
        bytes=st.st_size;
        db=(uint8_t *)malloc(bytes);
        if (!db) return stop("Database memory");
        FILE *f=fopen(name,"rb");
        if (!f) return stop("Open SAVETYPE.SDB",errno);
        errno=0;
        bool ok=fread(db,1,bytes,f)==bytes && fgetc(f)==EOF && !ferror(f);
        int code=errno;
        if (fclose(f)) return stop("Close SAVETYPE.SDB",errno);
        return ok || stop("Read SAVETYPE.SDB",code);
    }

    bool file(const char *leaf,const struct stat &st,bool) {
        if (ignore(leaf)) return true;
        if (st.st_size<0x160) { ++skipped; return true; }
        // Buffered stdio can read past the first sector. Keep the transfer
        // aligned and bounded, then validate only the 0x160-byte DS header.
        alignas(4) uint8_t h[512];
        const size_t wanted=st.st_size<512 ? (size_t)st.st_size : sizeof h;
        for (unsigned attempt=0; ; ++attempt) {
            int fd=open(path,O_RDONLY);
            if (fd<0) return stop("Open .nds header",errno);
            ssize_t n=read(fd,h,wanted);
            const int code=n<0 ? errno : EIO;
            if (close(fd)) return stop("Close .nds header",errno);
            if (n==(ssize_t)wanted) {
                if (attempt && !unreadable) {
                    firstLeaf[0]=0;
                    firstCluster=0;
                    firstError=0;
                }
                recovered+=attempt;
                break;
            }
            if (!unreadable) {
                firstCluster=(uint32_t)st.st_ino;
                firstError=code;
                snprintf(firstLeaf,sizeof firstLeaf,"%s",leaf);
            }
            // Never retry a removed cart or a latched NAND/bus failure.
            if (code!=EIO || (poll && !poll())) return stop("Read .nds header",code);
            if (attempt) {
                ++unreadable;
                return true; // Continue collecting other rows for the ERR report.
            }
        }
        const uint8_t *id=h+12;
        for (unsigned i=0;i<6;++i)
            if (!(id[i]>='A' && id[i]<='Z') && !(id[i]>='0' && id[i]<='9')) {
                ++skipped;
                return true;
            }
        unsigned crc=h[0x15e] | (unsigned)h[0x15f]<<8;
        if ((h[18]!=0 && h[18]!=2 && h[18]!=3) || !memcmp(id,"PASS",4) || !memcmp(id+4,"00",2) ||
            (!memcmp(h,"GODMODE9N",9) && !memcmp(id,"HGMN",4)) ||
            nrio_safe_mode_crc16(h+0xc0,0x9c)!=0xcf56 || nrio_safe_mode_crc16(h,0x15e)!=crc) {
            ++skipped;
            return true;
        }
        if (games==limit) return stop("512 game limit");
        struct dsi_review content{};
        if (h[18]) {
            if (poll && !poll()) return stop("Scan stopped");
            content=dsi_review_file(path);
            if (content.arm9i==DSI_IO || content.arm7i==DSI_IO)
                return stop("Read DSi program",EIO);
            if (content.arm9i || content.arm7i) ++incomplete;
        }
        char selector='-';
        bool conflict=false;
        for (size_t i=0;i<bytes;i+=8) {
            const auto *r=db+i;
            if (!memcmp(id,r,4) && r[4]<=4 && !r[5] && !r[6] && !r[7]) {
                if (selector=='-') selector='0'+r[4];
                else if (selector!='0'+r[4]) conflict=true;
            }
        }
        char marker[sizeof path];
        strcpy(marker,path);
        strcpy(marker+strlen(marker)-4,".4MB");
        struct stat flag;
        bool found=!stat(marker,&flag);
        if (!found && errno!=ENOENT) return stop("Check .4MB marker",errno);
        unsigned force=found && S_ISREG(flag.st_mode) && flag.st_size==0;
        bool markerProblem=found && !force;
        if (conflict || markerProblem || (force && selector!='-' && selector!='4')) ++conflicts;
        int n=snprintf(text+used,sizeof text-used,"%.4s,%u,%u,%04X,%c,%u,%s,%s,%c,%u,%u\n",
                       (const char *)id,(unsigned)h[30],(unsigned)h[18],crc,selector,force,
                       h[18]?nrio_part_label(content.arm9i):"-",
                       h[18]?nrio_part_label(content.arm7i):"-",
                       h[18]?(content.ntr&&!content.nand?'1':'0'):'-',
                       (unsigned)conflict,(unsigned)markerProblem);
        if (n<0 || (size_t)n>=sizeof text-used) return stop("Report size limit");
        used+=n;
        ++games;
        return true;
    }
    bool scan(bool (*keepGoing)()) {
        poll=keepGoing;
        if (!loadDatabase() || !b7review::walkFiles(*this,false) || (poll && !poll())) return false;
        return !unreadable || stop("Read .nds header",firstError);
    }
};
}
