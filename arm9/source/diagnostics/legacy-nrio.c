// Legacy NRIO virtual sector reader. Never installed as the writable cart driver.
#include "legacy-nrio.h"
#include "recovery/region-recovery.h"
#include <string.h>
#include <stdlib.h>

const uint32_t legacy_offsets[]={0xc41c000,0xc45c000,0xc49c000};
const uint32_t legacy_crc[]={0xc97a7436,0x6f63e35a,0xd02530c3};

static unsigned half(const uint8_t *p) { return p[0] | p[1]<<8; }
static uint32_t word(const uint8_t *p) { return half(p) | (uint32_t)half(p+2)<<16; }

static bool stable(struct legacy_volume *v, uint32_t sector, unsigned count, void *out)
{
    return count && count<=32 && sector<v->capacity && count<=v->capacity-sector &&
           v->raw(sector,count,out) && v->raw(sector,count,v->scratch) &&
           !memcmp(out,v->scratch,count*512);
}

// In live mode read one B7 map sector per 128 pointers. Snapshot mode
// never mixes addresses from another map, even on a failed read.
bool legacy_read_sectors(struct legacy_volume *v, unsigned lba, unsigned count, void *output)
{
    uint8_t *out=output;
    if (!count || lba>=v->sectors || count>v->sectors-lba) return false;
    while (count) {
        unsigned index=lba/32, offset=lba%32, n=32-offset;
        if (n>count) n=count;
        if (index>=v->capacity/32) return false;
        if (v->snapshot) {
            if (index>=v->map_pages*4096u) return false;
        } else {
            unsigned addr=0x02000000u+(index/128)*512;
            if (!v->b7(addr,v->map) || !v->b7(addr,v->scratch) ||
                memcmp(v->map,v->scratch,512)) return false;
            index%=128;
        }
        unsigned ptr=v->map[index];
        if (ptr<0x200000 || ptr%LEGACY_CHUNK || ptr/512>v->capacity-32 ||
            !stable(v,ptr/512+offset,n,out)) return false;
        lba+=n;
        count-=n;
        out+=512*n;
    }
    return true;
}

// Cache locations are hints for archived layouts, not a general device ID.
// Only accept one complete set, never splice different generations together.
static bool cached_map(struct legacy_volume *v, unsigned pages,
                       const uint32_t *offsets, const uint32_t *crcs)
{
    for (unsigned i=0; i<pages; ++i) {
        uint32_t *p=v->map+i*4096;
        if (!stable(v,offsets[i]/512,32,p) ||
            (nrio_update_crc32(UINT32_MAX,(uint8_t*)p,LEGACY_CHUNK)^UINT32_MAX)!=crcs[i])
            return false;
    }
    v->map_pages=pages;
    return true;
}

static bool open_volume(struct legacy_volume *v)
{
    uint8_t boot[512] __attribute__((aligned(4)));
    if (!legacy_read_sectors(v,0,1,boot) || half(boot+510)!=0xaa55 || half(boot+11)!=512 ||
        memcmp(boot+54,"FAT16   ",8) || boot[16]!=2) return false;
    v->sectors=half(boot+19) ? half(boot+19) : word(boot+32);
    v->block=boot[13];
    unsigned reserved=half(boot+14), length=half(boot+22);
    v->root_entries=half(boot+17);
    if (!reserved || !length || length>256 || !v->root_entries ||
        v->root_entries>LEGACY_LIMIT || v->block<32 || v->block>128 ||
        (v->block & (v->block-1)) || v->sectors>v->capacity) return false;
    v->root=reserved+2*length;
    v->data=v->root+(v->root_entries+15)/16;
    if (v->data>=v->sectors) return false;
    // Older BPBs sometimes advertise more clusters than fit in their FAT.
    // Bound all access in memory. Keep both FAT copies and the BPB unchanged.
    v->clusters=(v->sectors-v->data)/v->block+2;
    if (v->clusters>length*256) v->clusters=length*256;
    if (v->clusters<4087 || v->clusters>65526) return false;
    for (unsigned i=0;i<2;i++)
        if (!legacy_read_sectors(v,reserved+i*length,length,v->fat[i]) ||
            v->fat[i][0]!=(0xff00|boot[21]) || v->fat[i][1]<0xfff8) return false;
    return true;
}

bool legacy_open(struct legacy_volume *v, bool snapshot)
{
    if (v->capacity<4096 || v->capacity>0x800000) return false;
    v->snapshot=snapshot;
    v->sectors=v->capacity;
    v->map_pages=0;
    v->single_fat=false;
    if (snapshot) {
        static const uint32_t newer[]={0x11650000,0x11690000,0x116d0000,0x116dc000};
        static const uint32_t sums[]={0x207f1fd0,0x6f63e35a,0x4562612e,0xc910405f};
        if (!cached_map(v,4,newer,sums) && !cached_map(v,3,legacy_offsets,legacy_crc))
            return false;
    }
    return open_volume(v);
}

// A legacy metadata snapshot can contain the volume boot record exactly
// one 256 KiB block before its first map page. Do not infer later pages
// from proximity: a subsequent generation can occupy the same region.
bool legacy_scan(struct legacy_volume *v, legacy_scan_fn notify)
{
    if (!v || !v->raw || !notify || v->capacity<0x40000 || v->capacity>0x400000) return false;
    const uint32_t stride=0x40000/512;
    for (unsigned lba=0x200000/512+stride;lba<=v->capacity-32;lba+=32) {
        if (!(lba%2048) && notify(lba,v->capacity,false)<=0) return false;
        uint32_t *map=v->map;
        if (!v->raw(lba,1,map) || map[0]!=(lba-stride)*512) continue;
        if (!stable(v,lba,32,map) || map[0]!=(lba-stride)*512) continue;
        // Use unused FAT workspace to reject duplicate physical pointers.
        uint8_t *seen=(uint8_t *)v->fat;
        memset(seen,0,0x4000);
        bool valid=true;
        for (unsigned i=0;i<4096;i++) {
            unsigned ptr=map[i];
            if (ptr==UINT32_MAX) continue;
            unsigned index=ptr/LEGACY_CHUNK;
            if (ptr<0x200000 || ptr%LEGACY_CHUNK || index>=v->capacity/32 ||
                ptr==lba*512 || (seen[index/8] & (1u<<(index%8)))) {
                valid=false;
                break;
            }
            seen[index/8]|=1u<<(index%8);
        }
        if (!valid || !stable(v,lba-stride,1,v->visited) ||
            memcmp(v->visited+3,"DSGBAFLS",8)) continue;
        v->snapshot=true;
        v->single_fat=false;
        v->map_pages=1;
        v->sectors=v->capacity;
        if (!open_volume(v)) continue;
        // Require the entire root directory to be readable twice before
        // offering this candidate. File reads still verify both FAT chains.
        for (unsigned at=v->root;at<v->data;at++) {
            if (!legacy_read_sectors(v,at,1,v->visited)) { valid=false; break; }
        }
        if (!valid) continue;
        int choice=notify(lba,v->capacity,true);
        if (choice>0) return true;
        if (choice<0) return false;
    }
    return false;
}

static bool visit(struct legacy_volume *v, unsigned c, unsigned copy, bool single)
{
    if (c<2 || c>=v->clusters || c>=0xfff0) return false;
    if (single ? v->fat[1-copy][c]!=0 : v->fat[0][c]!=v->fat[1][c]) return false;
    uint8_t bit=1u<<(c%8);
    if (v->visited[c/8]&bit) return false;
    v->visited[c/8]|=bit;
    unsigned next=v->fat[copy][c];
    return next>=0xfff8 || (next>=2 && next<v->clusters && next<0xfff0);
}

// Restore checked VFAT names. Fall back to the short alias for damaged,
// oversized or non-ASCII names rather than using unchecked path components.
struct long_name { char text[131]; unsigned left, sum; };

static void name_piece(struct long_name *name, const uint8_t *e)
{
    static const uint8_t slots[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned seq=e[0]&0x3f;
    if (e[0]&0x40) {
        memset(name,0,sizeof *name);
        name->left=seq;
        name->sum=e[13];
    }
    if (!seq || seq>10 || (e[0]&0x80) || seq!=name->left ||
        name->sum!=e[13] || e[12] || half(e+26)) { name->left=255; return; }
    --name->left;
    for (unsigned i=0;i<13;i++) {
        unsigned c=half(e+slots[i]);
        if (!c || c==0xffff) continue;
        if (c<32 || c>126 || strchr("/\\:*?\"<>|",c)) { name->left=255; return; }
        name->text[(seq-1)*13+i]=(char)c;
    }
}

int legacy_list(struct legacy_volume *v, uint16_t first, struct legacy_entry *out)
{
    uint8_t page[512] __attribute__((aligned(4)));
    struct long_name name={0};
    unsigned total=0,c=first;
    memset(v->visited,0,sizeof v->visited);
    do {
        if (c && !visit(v,c,0,false)) return -1;
        unsigned base=c ? v->data+(c-2)*v->block : v->root;
        unsigned entries=c ? v->block*16 : v->root_entries;
        for (unsigned i=0;i<entries;i++) {
            if (!(i%16) && !legacy_read_sectors(v,base+i/16,1,page)) return -1;
            const uint8_t *e=page+(i%16)*32;
            if (!e[0]) return (int)total;
            if (e[0]==229 || e[0]=='.') {name.left=255;continue;}
            if (e[11]==15) {name_piece(&name,e);continue;}
            if (e[11]&8) {name.left=255;continue;}
            if (total==LEGACY_LIMIT) return -1;
            struct legacy_entry *entry=&out[total++];
            entry->first=half(e+26);
            entry->bytes=word(e+28);
            entry->directory=(e[11]&16)!=0;
            if (entry->directory && entry->first<2) return -1;
            char *p=entry->alias;
            for (unsigned j=0;j<11;j++) {
                if (e[j]==' ') continue;
                if (j==8) *p++='.';
                *p++=e[j]>=33 && e[j]<127 && !strchr("/\\:*?\"<>|.",e[j]) ? e[j] : '_';
            }
            *p=0;
            unsigned sum=0;
            for(unsigned j=0;j<11;j++) sum=(((sum&1)<<7)+(sum>>1)+e[j])&255;
            size_t len=strlen(name.text);
            if (!name.left && len && len<sizeof entry->name && name.sum==sum &&
                name.text[len-1]!='.' && name.text[len-1]!=' ')
                strcpy(entry->name,name.text);
            else strcpy(entry->name,entry->alias);
            name.left=255;
        }
        c=c ? v->fat[0][c] : 0xffff;
    } while (c<0xfff8);
    return (int)total;
}

// Validate the whole chain before presenting a file to the copy engine.
// The second pass may seek back to the start for verification.
bool legacy_file_open(struct legacy_volume *v,const struct legacy_entry *entry,struct legacy_file *f)
{
    if (entry->directory || entry->bytes>INT32_MAX) return false;
    *f=(struct legacy_file){.size=entry->bytes};
    if (!f->size) return !entry->first;
    unsigned count=1+(f->size-1)/(v->block*512);
    if (count>v->clusters-2) return false;
    uint16_t *chain=malloc(count*sizeof(*chain));
    if (!chain) return false;
    memset(v->visited,0,sizeof v->visited);
    unsigned c=entry->first;
    if (c<2 || c>=v->clusters) { free(chain);return false; }
    // For file backups only, one table can be wholly unallocated while
    // the other has a complete chain. Never guess between two allocations.
    bool single=!v->fat[0][c] || !v->fat[1][c];
    unsigned copy=!v->fat[0][c];
    for (unsigned i=0;i<count;++i) {
        if (!visit(v,c,copy,single)) { free(chain); return false; }
        if (v->snapshot && v->map_pages==1) {
            unsigned first=v->data+(c-2)*v->block;
            unsigned countBytes=f->size-i*v->block*512;
            unsigned sectors=countBytes<v->block*512 ? (countBytes+511)/512 : v->block;
            if (first>=4096*32 || sectors>4096*32-first) { free(chain);return false; }
            for (unsigned j=first/32;j<=(first+sectors-1)/32;j++)
                if (v->map[j]==UINT32_MAX) { free(chain); return false; }
        }
        chain[i]=c;
        c=v->fat[copy][c];
    }
    if (c<0xfff8) { free(chain); return false; }
    if(single)v->single_fat=true;
    f->chain=chain;
    return true;
}

int legacy_file_read(struct legacy_volume *v,struct legacy_file *f,void *dst,unsigned size)
{
    if (size>f->size-f->position) size=f->size-f->position;
    unsigned total=0,cluster_bytes=v->block*512;
    static uint32_t buffer[LEGACY_CHUNK/4];
    while (total<size) {
        unsigned pos=f->position+total, c=f->chain[pos/cluster_bytes];
        unsigned sector=v->data+(c-2)*v->block+(pos%cluster_bytes)/512;
        unsigned skip=pos%512, n=LEGACY_CHUNK-pos%LEGACY_CHUNK;
        if (n>size-total) n=size-total;
        if (!legacy_read_sectors(v,sector,(n+skip+511)/512,buffer)) return -1;
        memcpy((uint8_t*)dst+total,(uint8_t*)buffer+skip,n);
        total+=n;
    }
    f->position+=total;
    return total;
}
