#include "full-dump.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

// Two distinct sectors so a torn checkpoint leaves the preceding one usable.
// All counts are in 512-byte sectors, including on a 2 GiB cartridge.
struct checkpoint {
    char magic[8];
    uint32_t id, sectors, fingerprint, saved, crc, tail;
    char name[24];
    uint8_t reserved[452];
    uint32_t check;
};
_Static_assert(sizeof(struct checkpoint)==512, "checkpoint size");

static uint32_t checksum(const struct checkpoint *c)
{
    return crc32(0,(const Bytef *)c,sizeof(*c)-4);
}

static bool absent(const char *path)
{
    return access(path,F_OK)!=0 && errno==ENOENT;
}

static bool paths(struct full_dump *j,const char *root,unsigned index)
{
    if (index) snprintf(j->name,sizeof j->name,"nrio-full-%03u",index);
    else strcpy(j->name,"nrio-full");
    if (strlen(root)+strlen(j->name)+7>sizeof j->part) return false;
    snprintf(j->part,sizeof j->part,"%s/%s.part",root,j->name);
    snprintf(j->final,sizeof j->final,"%s/%s.bin",root,j->name);
    snprintf(j->record,sizeof j->record,"%s/%s.rsm",root,j->name);
    return true;
}

// NAND IDs describe a model, not a serial number. Also sample the boot,
// map, filesystem and distant data pages. Check the resume edge separately.
static bool identify(const struct full_dump *j,const struct full_io *io,void *buf,uint32_t *out)
{
    const uint32_t at[]={0,512,6144,32768,j->sectors/2,j->sectors-4};
    uint32_t crc=0;
    for (size_t i=0;i<sizeof at/sizeof *at;i++) {
        if (at[i]>j->sectors-4) continue;
        if (!io->read(at[i],4,buf)) return false;
        crc=crc32(crc,buf,2048);
    }
    *out=crc;
    return true;
}

static bool load_record(struct full_dump *j)
{
    struct stat st;
    if (stat(j->part,&st) || !S_ISREG(st.st_mode) ||
        (uint64_t)st.st_size>(uint64_t)j->sectors*512) return false;
    const uint32_t bytes=st.st_size;
    j->existing=bytes;
    if (stat(j->record,&st) || !S_ISREG(st.st_mode) || st.st_size!=1024) return false;
    int fd=open(j->record,O_RDONLY);
    if (fd<0) return false;
    struct checkpoint c;
    bool found=false;
    for (unsigned i=0;i<2;i++) {
        if (read(fd,&c,sizeof c)!=sizeof c) break;
        if (memcmp(c.magic,"NRIODMP1",8) || c.check!=checksum(&c) ||
            strncmp(c.name,j->name,sizeof c.name) || c.id!=j->id || c.sectors!=j->sectors ||
            c.fingerprint!=j->fingerprint || c.saved>bytes/512 ||
            (c.saved!=j->sectors && c.saved%FULL_CHUNK) ||
            (uint64_t)bytes>(uint64_t)(c.saved+FULL_INTERVAL)*512 ||
            (found && c.saved<=j->saved)) continue;
        j->saved=c.saved;
        j->crc=c.crc;
        j->tail=c.tail;
        j->slot=i;
        found=true;
    }
    return close(fd)==0 && found;
}

enum full_result full_plan(struct full_dump *j,const char *root,uint32_t id,uint32_t sectors,
                           bool fresh,const struct full_io *io,void *buf)
{
    memset(j,0,sizeof *j);
    j->sectors=sectors;
    j->id=id;
    j->slot=2; // New job. A valid zero-progress checkpoint is resumable too.
    if (sectors<4 || sectors>UINT32_MAX/512 || !identify(j,io,buf,&j->fingerprint))
        return FULL_READ;
    if (!fresh) {
        DIR *dir=opendir(root);
        if (!dir) return FULL_NAMES;
        struct dirent *entry;
        while ((entry=readdir(dir))) {
            const char *n=entry->d_name;
            if (strncasecmp(n,"nrio-full",9)) continue;
            unsigned i=0;
            if (n[9]=='-' && strlen(n)==17) i=strtoul(n+10,NULL,10);
            struct full_dump candidate=*j;
            if (i>999 || !paths(&candidate,root,i)) continue;
            if (strcasecmp(strrchr(candidate.record,'/')+1,n) || !absent(candidate.final)) continue;
            if (load_record(&candidate) && (j->slot==2 || candidate.saved>j->saved)) *j=candidate;
        }
        closedir(dir);
        if (j->slot!=2) return FULL_OK;
    }
    for (unsigned i=0;i<1000;i++) {
        if (!paths(j,root,i)) break;
        if (absent(j->final) && absent(j->part) && absent(j->record)) return FULL_OK;

    }
    return FULL_NAMES;
}

static bool checkpoint(struct full_dump *j,int data,int record,uint32_t done,uint32_t crc,uint32_t tail)
{
    struct checkpoint c={.magic="NRIODMP1",.id=j->id,.sectors=j->sectors,
        .fingerprint=j->fingerprint,.saved=done,.crc=crc,.tail=tail};
    strcpy(c.name,j->name);
    c.check=checksum(&c);
    unsigned slot=j->slot==0 ? 1 : 0;
    // Never advertise progress until the corresponding data has been flushed.
    if (fsync(data) || lseek(record,slot*512,SEEK_SET)!=(off_t)(slot*512) ||
        write(record,&c,512)!=512 || fsync(record)) return false;
    j->saved=done;
    j->crc=crc;
    j->tail=tail;
    j->slot=slot;
    return true;
}

static enum full_result copy(struct full_dump *j,int data,int record,const struct full_io *io,void *buf)
{
    uint32_t done=0,crc=0,tail=0;
    // Reading the SD prefix also positions the descriptor at the safe boundary.
    // Never append blindly after unflushed or incomplete trailing bytes.
    while (done<j->saved) {
        if (!io->progress(true,done,j->saved)) return FULL_PAUSED;
        uint32_t count=j->saved-done;
        if (count>FULL_CHUNK) count=FULL_CHUNK;
        if (read(data,buf,count*512)!=(ssize_t)(count*512)) return FULL_CORRUPT;
        crc=crc32(crc,buf,count*512);
        done+=count;
    }
    if (crc!=j->crc) return FULL_CORRUPT;
    if (done) {
        uint32_t count=(done-1)%FULL_CHUNK+1;
        if (!io->read(done-count,count,buf)) return FULL_READ;
        if (crc32(0,buf,count*512)!=j->tail) return FULL_CHANGED;
    }
    enum full_result result=FULL_OK;
    while (done<j->sectors) {
        if (!io->progress(false,done,j->sectors)) { result=FULL_PAUSED; break; }
        uint32_t count=j->sectors-done;
        if (count>FULL_CHUNK) count=FULL_CHUNK;
        if (!io->read(done,count,buf)) { result=FULL_READ; break; }
        if (write(data,buf,count*512)!=(ssize_t)(count*512)) return FULL_WRITE;
        crc=crc32(crc,buf,count*512);
        done+=count;
        if (done-j->saved>=FULL_INTERVAL || done==j->sectors) {
            tail=crc32(0,buf,count*512);
            if (!checkpoint(j,data,record,done,crc,tail)) return FULL_METADATA;
        }
    }
    if (done!=j->saved) {
        // A failed read can leave arbitrary bytes in buf. Recover the edge
        // checksum from the SD file in that case.
        if (result==FULL_READ) {
            if (lseek(data,-FULL_BUFFER,SEEK_CUR)<0 || read(data,buf,FULL_BUFFER)!=FULL_BUFFER)
                return FULL_WRITE;
        }
        tail=crc32(0,buf,FULL_BUFFER);
        if (!checkpoint(j,data,record,done,crc,tail)) return FULL_METADATA;
    }
    return result;
}

enum full_result full_run(struct full_dump *j,const struct full_io *io,void *buf)
{
    uint32_t fingerprint;
    if (!absent(j->final)) return FULL_RENAME;
    if (!identify(j,io,buf,&fingerprint)) return FULL_READ;
    if (fingerprint!=j->fingerprint) return FULL_CHANGED;
    bool fresh=j->slot==2;
    if (!fresh) {
        struct full_dump check=*j;
        if (!load_record(&check) || check.existing!=j->existing || check.saved!=j->saved || check.crc!=j->crc ||
            check.tail!=j->tail || check.slot!=j->slot) return FULL_METADATA;
    }
    int flags=O_RDWR|(fresh ? O_CREAT|O_EXCL : 0);
    int data=open(j->part,flags,0666);
    if (data<0) return FULL_WRITE;
    int record=open(j->record,flags,0666);
    enum full_result result=FULL_METADATA;
    if (record>=0) {
        struct checkpoint empty={0};
        if (!fresh || (write(record,&empty,512)==512 && write(record,&empty,512)==512 &&
                       checkpoint(j,data,record,0,0,0)))
            result=copy(j,data,record,io,buf);
        if (close(record)) result=FULL_METADATA;
    }
    if (close(data)) result=FULL_WRITE;
    if (result!=FULL_OK) return result;
    struct stat st;
    if (stat(j->part,&st) || (uint64_t)st.st_size!=(uint64_t)j->sectors*512)
        return FULL_WRITE;
    if (!absent(j->final) || rename(j->part,j->final)) return FULL_RENAME;
    unlink(j->record);
    return FULL_OK;
}
