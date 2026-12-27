// Optional hint for XuluMenu. Never changes whether a copy is accepted.
#include "copy-index.h"
#include <fcntl.h>
#include <unistd.h>
#include "../cart/launch-check.h"
#include "../cart/cart-dldi.h"

struct copy_observer nrio_observer;
struct copy_index {
    const DISC_INTERFACE *disk;
    uint32_t *lba;
    unsigned count, capacity;
    struct b7_cache *cache;
};

static bool index_read(void *ctx,uint32_t lba,uint8_t *data)
{
    struct copy_index *index=ctx;
    return index->disk->readSectors(lba,1,data);
}

static bool index_visit(void *ctx,uint32_t first,uint32_t count)
{
    struct copy_index *index=ctx;
    if (count%32 || count/32>index->capacity-index->count) return false;
    for (unsigned i=0;i<count;i+=32) index->lba[index->count++]=first+i;
    return true;
}

static void index_reset(struct copy_index *index)
{
    nrio_observer.count=0;
    free(index->cache);
    free(index->lba);
    memset(index,0,sizeof(*index));
}

static void index_begin(struct copy_index *index,const char *temp,uint64_t bytes)
{
    index_reset(index);
    if (bytes<512 || bytes>B7_MAX_BYTES) return;
    struct stat st;
    index->disk=nrioTool_mounted_cart_sectors();
    if (!index->disk || stat(temp,&st) || !st.st_ino || (uint64_t)st.st_size!=bytes) return;
    // The launcher's chain fingerprint includes the whole final cluster.
    // Up to four 16 KiB chunks fit in a DS FAT cluster.
    unsigned needed=(bytes+B7_CHUNK_BYTES-1)/B7_CHUNK_BYTES;
    index->capacity=(needed+3)&~3u;
    index->lba=malloc(index->capacity*4);
    struct nrio_launch_chain chain;
    if (!index->lba || nrio_walk_launch_chain(index_read,NULL,index_visit,index,st.st_ino,
            bytes,&chain)!=NRIO_LAUNCH_CHAIN_OK || index->count<needed) return;
    index->cache=calloc(1,sizeof(struct b7_cache)+4*needed);
    if (!index->cache) return;
    index->cache->key=(struct b7_key){.magic=B7_MAGIC,.bytes=bytes,.cluster=st.st_ino,
        .chunks=needed,.rom_map=b7_hash(index->lba,index->count*4),
        .fix_map=b7_hash(NULL,0)};
    index->count=needed;
    // Never skip the unobserved tail or treat cluster slack as game bytes.
    if(bytes%B7_CHUNK_BYTES) index->cache->tag[needed-1]=1;
}

static void index_watch(struct copy_index *index,unsigned first,unsigned n)
{
    nrio_observer.count=0;
    if (!index->cache || first>index->count || n>index->count-first ||
        n>sizeof(nrio_observer.block)/sizeof(nrio_observer.block[0])) return;
    for (unsigned i=0;i<n;i++) nrio_observer.block[i]=(struct copy_window){.lba=index->lba[first+i]};
    nrio_observer.count=n;
}

static void index_finish(struct copy_index *index,const char *dest)
{
    struct stat st;
    struct b7_cache *c=index->cache;
    if (!c || stat(dest,&st) || st.st_ino!=c->key.cluster || st.st_size!=c->key.bytes) return;
    unsigned clean=0;
    for (unsigned i=0;i<index->count;i++) {
        if (!c->tag[i]) return;
        clean+=!(c->tag[i]&1);
    }
    if (!clean) return;
    c->key.modified=st.st_mtime;
    c->checksum=b7_checksum(c,index->count);
    char name[64];
    snprintf(name,sizeof(name),"cart:/DSYSTEM/%08lX.B74",(unsigned long)c->key.header);
    // Allow only a fresh hint. Never replace another file, a watched
    // cache or an existing repair record. A failed hint cannot fail a copy.
    int fd=open(name,O_CREAT|O_EXCL|O_WRONLY,0666);
    if(fd<0)return;
    size_t len=sizeof(*c)+sizeof(uint32_t)*index->count;
    bool ok=write(fd,c,len)==(ssize_t)len && !fsync(fd);
    if(close(fd))ok=false;
    if(ok)nrio_indexed_chunks+=clean;
    else unlink(name);
}
