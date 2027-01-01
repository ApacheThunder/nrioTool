// A separate newlib device keeps the legacy map out of cart:/ and DLDI writes.
#include <nds.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include "cart/cart-probe.h"
#include "cart/slot1-watch.h"
#include "read_card.h"
#include "legacy-nrio.h"
#include "legacy-browser.h"

static struct legacy_volume *volume;
struct directory {
    struct legacy_entry *rows;
    unsigned count, cursor;
};

static bool raw(uint32_t lba,uint32_t count,void *out)
{
    return nrio_slot1_allowed() && nrio_recovery_read(lba,count,out);
}

static int fail(struct _reent *r,int err)
{
    r->_errno=err;
    return -1;
}

static int lookup(struct _reent *r,const char *path,struct legacy_entry *entry)
{
    if (!volume || !nrio_slot1_allowed()) return fail(r,ENODEV);
    if (strncmp(path,"legacy:/",8)) return fail(r,EINVAL);
    *entry=(struct legacy_entry){.directory=true};
    path+=8;
    if (!*path) return 0;
    struct legacy_entry *list=malloc(LEGACY_LIMIT*sizeof(*list));
    if (!list) return fail(r,ENOMEM);
    int error=0;
    while (*path) {
        if (!entry->directory) { error=ENOTDIR; break; }
        size_t len=strcspn(path,"/");
        int n=legacy_list(volume,entry->first,list);
        if (n<0) { error=EIO; break; }
        int match=-1;
        for (int i=0;i<n;i++) {
            if ((strlen(list[i].name)!=len || strncasecmp(path,list[i].name,len)) &&
                (strlen(list[i].alias)!=len || strncasecmp(path,list[i].alias,len))) continue;
            if (match>=0) { error=EIO; break; }
            match=i;
        }
        if (error) break;
        if (match<0) { error=ENOENT; break; }
        *entry=list[match];
        path+=len;
        if (*path) ++path;
    }
    free(list);
    return error ? fail(r,error) : 0;
}

static void describe(struct stat *st,bool dir,unsigned bytes)
{
    memset(st,0,sizeof *st);
    st->st_mode=dir ? S_IFDIR|0555 : S_IFREG|0444;
    st->st_size=bytes;
    st->st_nlink=1;
    st->st_blksize=512;
}

static int legacy_stat(struct _reent *r,const char *path,struct stat *st)
{
    struct legacy_entry item;
    if (lookup(r,path,&item)) return -1;
    describe(st,item.directory,item.bytes);
    return 0;
}

static DIR_ITER *open_dir(struct _reent *r,DIR_ITER *it,const char *path)
{
    struct legacy_entry item;
    if (lookup(r,path,&item)) return NULL;
    if (!item.directory) { fail(r,ENOTDIR); return NULL; }
    struct directory *d=it->dirStruct;
    d->rows=malloc(LEGACY_LIMIT*sizeof(*d->rows));
    if (!d->rows) { fail(r,ENOMEM); return NULL; }
    int n=legacy_list(volume,item.first,d->rows);
    if (n<0) { free(d->rows); fail(r,EIO); return NULL; }
    // Nested SD copies retain each parent iterator until its children close.
    struct legacy_entry *compact=realloc(d->rows,(n?n:1)*sizeof(*d->rows));
    if (compact) d->rows=compact;
    d->count=n;
    d->cursor=0;
    return it;
}

static int next_dir(struct _reent *r,DIR_ITER *it,char *name,struct stat *st)
{
    struct directory *d=it->dirStruct;
    if (!nrio_slot1_allowed()) return fail(r,ENODEV);
    if (d->cursor==d->count) return fail(r,0);
    const struct legacy_entry *item=&d->rows[d->cursor++];
    strcpy(name,item->name);
    if (st) describe(st,item->directory,item->bytes);
    return 0;
}

static int reset_dir(struct _reent *r,DIR_ITER *it)
{
    (void)r;
    ((struct directory*)it->dirStruct)->cursor=0;
    return 0;
}

static int close_dir(struct _reent *r,DIR_ITER *it)
{
    (void)r;
    free(((struct directory*)it->dirStruct)->rows);
    return 0;
}

static int open_file(struct _reent *r,void *fd,const char *path,int flags,int mode)
{
    (void)mode;
    if ((flags&O_ACCMODE)!=O_RDONLY || (flags&(O_CREAT|O_TRUNC|O_APPEND))) return fail(r,EROFS);
    struct legacy_entry item;
    if (lookup(r,path,&item)) return -1;
    if (item.directory) return fail(r,EISDIR);
    return legacy_file_open(volume,&item,fd) ? 0 : fail(r,EIO);
}

static ssize_t read_file(struct _reent *r,void *fd,char *out,size_t len)
{
    if (!volume || !nrio_slot1_allowed()) return fail(r,ENODEV);
    int n=legacy_file_read(volume,fd,out,len);
    return n<0 ? fail(r,EIO) : n;
}

static off_t seek_file(struct _reent *r,void *fd,off_t off,int from)
{
    struct legacy_file *f=fd;
    int64_t pos=off;
    if (from==SEEK_CUR) pos+=f->position;
    else if (from==SEEK_END) pos+=f->size;
    else if (from!=SEEK_SET) return fail(r,EINVAL);
    if (pos<0 || pos>f->size) return fail(r,EINVAL);
    f->position=pos;
    return pos;
}

static int file_stat(struct _reent *r,void *fd,struct stat *st)
{
    (void)r;
    describe(st,false,((struct legacy_file*)fd)->size);
    return 0;
}

static int close_file(struct _reent *r,void *fd)
{
    (void)r;
    free(((struct legacy_file*)fd)->chain);
    return 0;
}

static const devoptab_t device={
    .name="legacy", .structSize=sizeof(struct legacy_file), .open_r=open_file,
    .close_r=close_file,.read_r=read_file,.seek_r=seek_file,.stat_r=legacy_stat,
    .fstat_r=file_stat,.dirStateSize=sizeof(struct directory),.diropen_r=open_dir,
    .dirreset_r=reset_dir,.dirnext_r=next_dir,.dirclose_r=close_dir
};

static const char *mount_legacy(legacy_scan_fn scan)
{
    struct nrio_raw_info info;
    if (volume || !nrio_slot1_allowed() || nrio_cart_probe_is_foreign()) return NULL;
    volume=calloc(1,sizeof *volume);
    if (!volume) return NULL;
    if (!nrio_open_cart_view(NRIO_RAW_MAIN_READ,&info)) goto failed;
    volume->raw=raw;
    volume->b7=cardReadDumpSector;
    volume->capacity=info.sectors;
    // Read-only recovery. Both routes check bounds and repeat reads. Snapshot
    // recovery additionally verifies every cached map page and its generation.
    if (scan) {
        if (!legacy_scan(volume,scan)) goto failed;
    } else if (!legacy_open(volume,false) && !legacy_open(volume,true)) goto failed;
    if (AddDevice(&device)<0) goto failed;
    if (scan) return "Partial";
    return volume->snapshot ? (volume->map_pages==4 ? "Snapshot" : "Older copy") : "Legacy";
failed:
    nrio_recovery_shutdown();
    free(volume);
    volume=NULL;
    return NULL;
}

const char *nrio_legacy_mount(void) { return mount_legacy(NULL); }
const char *nrio_legacy_find(legacy_scan_fn scan) { return mount_legacy(scan); }

void nrio_legacy_unmount(void)
{
    if (!volume) return;
    RemoveDevice("legacy:");
    nrio_recovery_shutdown();
    free(volume);
    volume=NULL;
}

bool nrio_legacy_used_one_fat(void) { return volume && volume->single_fat; }

bool nrio_legacy_sector(uint32_t sector,uint8_t *data)
{
    return volume && legacy_read_sectors(volume,sector,1,data);
}
uint32_t nrio_legacy_sectors(void) { return volume ? volume->sectors : 0; }
