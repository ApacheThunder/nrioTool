// Logical FAT checker. No raw NAND erase/program interface is available here.
#include "fat-audit.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>

enum { USED=1, WALK=2, INCOMING=4, VISITED=8, DIRECTORY=16, MAX_DIRS=4096 };
struct dir { uint32_t first, parent; };
struct scan {
    struct fa_volume *v;
    const struct fa_io *io;
    FILE *report;
    struct dir *queue;
    unsigned pending, issues;
    uint16_t *remaining;
};

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1]<<8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p+2)<<16; }
static bool fail(struct fa_volume *v,const char *s) { v->failure=s; return false; }
void fa_free(struct fa_volume *v)
{
    free(v->proposed); free(v->fat[0]); free(v->fat[1]); free(v->mark);
    memset(v,0,sizeof *v);
}

static bool get(struct scan *s,uint32_t sector,uint8_t *out)
{
    if (s->io->poll && !s->io->poll(sector)) return fail(s->v,"Scan cancelled");
    if (sector>=s->io->capacity || !s->io->read(sector,out)) {
        if (s->report) fprintf(s->report,"Read failed at sector %lu\n",(unsigned long)sector);
        return fail(s->v,"Sector read or mapping failed");
    }
    return true;
}

static uint32_t pos(const struct fa_volume *v,uint32_t c) { return c*v->bits/8; }
static uint32_t value(const struct fa_volume *v,unsigned copy,uint32_t c)
{
    const uint8_t *p=v->fat[copy]+pos(v,c);
    if (v->bits==32) return le32(p)&0xfffffff;
    if (v->bits==16) return le16(p);
    return (le16(p)>>(c%2*4))&4095;
}
static uint32_t link_at(const struct fa_volume *v,uint32_t c)
{
    uint32_t a=value(v,v->active,c);
    return !a && v->mirrored ? value(v,1,c) : a;
}
static uint32_t bad(const struct fa_volume *v) { return v->bits==32?0xffffff7:v->bits==16?0xfff7:0xff7; }
static bool valid(const struct fa_volume *v,uint32_t c) { return c>=2 && c<v->limit && c<bad(v)-7; }
static uint32_t sector_of(const struct fa_volume *v,uint32_t c) { return v->data+(c-2)*v->spc; }

static bool load(struct scan *s)
{
    struct fa_volume *v=s->v;
    uint8_t *b=v->boot;
    if (!get(s,0,b)) return false;
    v->sectors=le16(b+19)?le16(b+19):le32(b+32);
    v->spc=b[13]; v->copies=b[16]; v->start=le16(b+14);
    v->size=le16(b+22)?le16(b+22):le32(b+36);
    v->root_entries=le16(b+17);
    if (le16(b+510)!=0xaa55 || le16(b+11)!=512 || !v->start || !v->spc ||
        v->spc>128 || (v->spc&(v->spc-1)) || !v->size || v->size>4096 ||
        v->sectors>s->io->capacity || v->sectors>0x800000 ||
        (v->copies!=1 && v->copies!=2)) return fail(v,"Unsupported FAT geometry");
    v->root=v->start+v->size*v->copies;
    v->data=v->root+(v->root_entries+15)/16;
    if (v->data>=v->sectors) return fail(v,"Invalid data bounds");
    uint32_t n=(v->sectors-v->data)/v->spc;
    if (!n) return fail(v,"Empty data region");
    if ((le16(b+19) && le32(b+32)) || (b[21]!=0xf0 && b[21]<0xf8))
        return fail(v,"Invalid FAT boot fields");
    v->bits=n<4085?12:n<65525?16:32;
    if (v->bits==32) {
        if (v->root_entries || le16(b+22) || le16(b+42)) return fail(v,"Invalid FAT32 header");
        v->root_cluster=le32(b+44);
        if (le16(b+40)&128) {
            v->active=le16(b+40)&15;
            if (v->active>=v->copies) return fail(v,"Invalid active FAT");
        }
    } else if (!v->root_entries || !le16(b+22)) return fail(v,"Missing FAT root directory");
    v->mirrored=v->copies==2 && !(v->bits==32 && (le16(b+40)&128));
    v->limit=n+2;
    uint32_t entries=v->size*4096/v->bits;
    if (v->limit>entries) {
        if (!s->io->legacy && memcmp(b+3,"DSGBAFLS",8)) return fail(v,"FAT too short for volume");
        v->limit=entries; v->clipped=true;
    }
    if (v->limit<3) return fail(v,"Invalid FAT bounds");
    if (v->bits==32 && !valid(v,v->root_cluster)) return fail(v,"Invalid root cluster");
    v->mark=calloc(v->limit,1);
    if (!v->mark) return fail(v,"Not enough RAM");
    for (unsigned i=0;i<v->copies;i++) {
        v->fat[i]=malloc(v->size*512);
        if (!v->fat[i]) return fail(v,"Not enough RAM");
        for (unsigned j=0;j<v->size;j++)
            if (!get(s,v->start+i*v->size+j,v->fat[i]+512*j)) return false;
        if (i==v->active || v->mirrored) {
            if (v->fat[i][0]!=b[21] || value(v,i,0)<bad(v)-7 || value(v,i,1)<=bad(v))
                v->result.invalid++;
        }
    }
    if (v->mirrored) for (uint32_t i=0;i<v->limit;i++) {
        uint32_t a=value(v,0,i), b2=value(v,1,i);
        if (a==b2) continue;
        if (s->report && v->differ<256)
            fprintf(s->report,"Cluster %lu FAT1 %08lX FAT2 %08lX\n",(unsigned long)i,(unsigned long)a,(unsigned long)b2);
        v->differ++;
        uint32_t x=a|b2;
        if ((a && b2) || !valid(v,i) || (!valid(v,x) && x<=bad(v)) ||
            (v->bits==12 && pos(v,i)%512==511)) v->conflict++;
    }
    return true;
}

static void issue(struct scan *s,const char *what,uint32_t c)
{
    if (s->report && s->issues++<256)
        fprintf(s->report,"%s at cluster %lu\n",what,(unsigned long)c);
}

static bool walk(struct scan *s,uint32_t head,uint32_t bytes,bool dir)
{
    struct fa_volume *v=s->v;
    struct fa_counts *r=&v->result;
    if (!head && !bytes && !dir) return true;
    uint32_t c=head, count=0;
    while (true) {
        if (!valid(v,c)) { r->invalid++; issue(s,"Invalid link",c); break; }
        if (v->mark[c]&USED) {
            if (v->mark[c]&WALK) { r->loops++; issue(s,"Loop",c); }
            else { r->shared++; issue(s,"Cross-link",c); }
            break;
        }
        v->mark[c]|=WALK|USED|(dir?DIRECTORY:0);
        ++count;
        uint32_t next=link_at(v,c);
        if (next>bad(v)) break;
        c=next;
    }
    c=head;
    for (uint32_t i=0;i<count;i++) {
        v->mark[c]&=~WALK;
        c=link_at(v,c);
    }
    if (!dir && count!=(bytes?1+(bytes-1)/(512*v->spc):0)) {
        ++r->sizes; issue(s,"File size mismatch",head);
    }
    return count>0;
}

static bool directory(struct scan *s,struct dir d)
{
    struct fa_volume *v=s->v;
    struct fa_counts *r=&v->result;
    bool fixed=!d.first;
    uint32_t c=d.first;
    if (!fixed) {
        uint32_t issues=r->invalid+r->loops+r->shared;
        bool walked=walk(s,c,0,true);
        if (issues!=r->invalid+r->loops+r->shared) {
            free(s->remaining);
            s->remaining=NULL;
        }
        if (!walked) return true;
    }
    unsigned lfn=0,checksum=0;
    bool longname=false;
    do {
        if (!fixed) v->mark[c]|=VISITED;
        uint32_t start=fixed?v->root:sector_of(v,c);
        unsigned sectors=fixed?v->data-v->root:v->spc;
        for (unsigned i=0;i<sectors;i++) {
            uint8_t buf[512] __attribute__((aligned(4)));
            if (!get(s,start+i,buf)) return false;
            r->dirs_crc=crc32(r->dirs_crc,buf,512);
            for (unsigned j=0;j<16;j++) {
                const uint8_t *e=buf+32*j;
                if (!*e || (fixed && i*16+j>=v->root_entries)) goto end;
                if (*e==0xe5) { longname=false; continue; }
                if (e[11]==15) {
                    if (*e&64) { if (longname) ++r->entries; lfn=*e&63; checksum=e[13]; longname=true; }
                    if (!longname || (*e&0x80) || !lfn || lfn>20 || lfn!=(*e&63) || e[12] || le16(e+26) || checksum!=e[13]) {
                        ++r->entries; longname=false;
                    } else --lfn;
                    continue;
                }
                if (longname) {
                    unsigned sum=0;
                    for (int k=0;k<11;k++) sum=(((sum>>1)|((sum&1)<<7))+e[k])&255;
                    if (lfn || sum!=checksum) ++r->entries;
                    longname=false;
                }
                uint32_t head=le16(e+26);
                if (v->bits==32) head|=(uint32_t)le16(e+20)<<16;
                bool sub=(e[11]&16)!=0;
                if ((e[11]&192) || (sub && (e[11]&8)) || *e==' ') ++r->entries;
                if (e[11]&8) {
                    if (head || le32(e+28) || d.first!=v->root_cluster) ++r->entries;
                    continue;
                }
                for (unsigned k=0;k<11;k++) {
                    if (!k && e[k]==5) continue;
                    if (e[k]<32 || strchr("\"*+,/:;<=>?[\\]|",e[k])) {
                        ++r->entries;
                        break;
                    }
                }
                if (*e=='.') {
                    bool parent=!memcmp(e,"..         ",11);
                    if (d.first==v->root_cluster || le32(e+28) || (!parent && memcmp(e,".          ",11)) || !sub || head!=(parent?d.parent:d.first))
                        ++r->entries;
                    continue;
                }
                uint32_t bytes=le32(e+28);
                if (sub) {
                    if (bytes || !valid(v,head)) ++r->entries;
                    if (!valid(v,head)) continue;
                    if (s->pending>=MAX_DIRS) return fail(v,"Directory limit reached");
                    s->queue[s->pending++]=(struct dir){head,d.first==v->root_cluster?0:d.first};
                } else {
                    ++r->files;
                    if (s->remaining && (head || bytes)) {
                        uint32_t need=bytes ? 1+(bytes-1)/(512*v->spc) : 0;
                        if (!valid(v,head) || !need || need>v->limit-2 || s->remaining[head]) {
                            free(s->remaining);
                            s->remaining=NULL;
                        } else s->remaining[head]=need;
                    }
                    walk(s,head,bytes,false);
                }
            }
        }
        if (fixed) break;
        c=link_at(v,c);
    } while (valid(v,c) && (v->mark[c]&DIRECTORY) && !(v->mark[c]&VISITED));
end:
    if (longname) ++r->entries;
    return true;
}

#include "fat-reconstruct.inc"

bool fa_scan(const struct fa_io *io,struct fa_volume *v,FILE *report,bool deep)
{
    memset(v,0,sizeof *v);
    struct scan s={.v=v,.io=io,.report=report};
    if (!load(&s)) return false;
    s.queue=malloc(MAX_DIRS*sizeof *s.queue);
    if (!s.queue) return fail(v,"Not enough RAM");
    if (v->bits==16 && v->mirrored && v->conflict && !v->clipped && v->limit<=0xfff0)
        s.remaining=calloc(v->limit,sizeof *s.remaining);
    s.queue[s.pending++]=(struct dir){v->root_cluster,0};
    while (s.pending) {
        struct dir d=s.queue[--s.pending];
        ++v->result.dirs;
        if (!directory(&s,d)) { free(s.remaining); free(s.queue); return false; }
    }
    free(s.queue);
    if (s.remaining) {
        reconstruct(&s);
        free(s.remaining);
    }
    for (uint32_t c=2;c<v->limit;c++) {
        uint32_t next=link_at(v,c);
        if (next==bad(v)) { v->result.bad++; issue(&s,"Marked bad",c); continue; }
        if (v->mark[c]&USED) {
            if (deep && !(v->mark[c]&DIRECTORY)) {
                uint8_t buf[512] __attribute__((aligned(4)));
                for (unsigned i=0;i<v->spc;i++)
                    if (!get(&s,sector_of(v,c)+i,buf)) return false;
            }
            continue;
        }
        if (!next) continue;
        ++v->result.lost;
        if (!v->mirrored || value(v,0,c)==value(v,1,c)) {
            ++v->recoverable;
            issue(&s,"Orphan",c);
        } else issue(&s,"Unowned mirror discrepancy",c);
        if (valid(v,next)) v->mark[next]|=INCOMING;
        else if (next<=bad(v)) ++v->result.invalid;
    }
    const struct fa_counts *r=&v->result;
    v->errors=r->invalid+r->loops+r->shared+r->sizes+r->entries;
    v->complete=true;
    v->eligible=v->mirrored && !io->legacy && !v->clipped && v->differ && !v->conflict &&
        !v->errors && !r->lost && !r->bad;
    if (report) fprintf(report,"Sectors %lu, sectors/cluster %u, FAT sectors per copy %lu, data LBA %lu\n",
        (unsigned long)v->sectors,v->spc,(unsigned long)v->size,(unsigned long)v->data);
    if (report && v->proposed)
        fprintf(report,"Offline FAT16 candidate: %u conflicts checked against ownership and length, "
                "%u unreferenced clusters to preserve. Use fat-rebuild on a logical image. No cart writes.\n",
                v->conflict,v->fragments);
    if (report && v->clipped) fputs("BPB exceeds FAT capacity. Bounded read-only scan.\n",report);
    if (report && v->differ) fputs("Chain counts use the union of missing links. Conflicting links use FAT1 for inspection only.\n",report);
    if (report) fprintf(report,"FAT%u, %u copies, %u differences, %u conflicts, %u files, %u directories\n"
        "Invalid %u, loops %u, cross-links %u, sizes %u, entries %u, orphan clusters %u, marked bad %u\n",
        v->bits,v->copies,v->differ,v->conflict,r->files,r->dirs,r->invalid,r->loops,r->shared,
        r->sizes,r->entries,r->lost,r->bad);
    return true;
}

// Export only unreachable chains agreed by both tables. Keep any interrupted
// output under a temporary name, and never modify either allocation table.
bool fa_recover(const struct fa_io *io,struct fa_volume *v,const char *folder,unsigned *files)
{
    *files=0;
    if (!v->complete || !v->recoverable || v->conflict || v->errors || !folder || strlen(folder)>64) return false;
    struct scan s={.io=io,.v=v};
    for (uint32_t c=2;c<v->limit;c++) v->mark[c]&=~VISITED;
    for (unsigned pass=0;pass<2;pass++) for (uint32_t head=2;head<v->limit;head++) {
        uint32_t c=head, n=0;
        if ((v->mark[c]&(USED|VISITED)) || (!pass && (v->mark[c]&INCOMING))) continue;
        while (valid(v,c) && !(v->mark[c]&(USED|VISITED))) {
            uint32_t next=link_at(v,c);
            if (!next || next==bad(v) || (v->mirrored && value(v,0,c)!=value(v,1,c))) break;
            v->mark[c]|=VISITED;
            ++n; c=next;
        }
        if (!n) continue;
        if (*files>=1024 || n>UINT32_MAX/(v->spc*512)) return false;
        char path[96],tmp[96];
        snprintf(path,sizeof path,"%s/C%07lX.CHK",folder,(unsigned long)head);
        snprintf(tmp,sizeof tmp,"%s/C%07lX.TMP",folder,(unsigned long)head);
        struct stat st;
        if (!stat(path,&st) || errno!=ENOENT || !stat(tmp,&st) || errno!=ENOENT) return false;
        FILE *f=fopen(tmp,"wb");
        if (!f) return false;
        uint8_t data[512] __attribute__((aligned(4)));
        bool ok=true;
        uint32_t sum=0;
        c=head;
        for (uint32_t i=0;i<n && ok;i++,c=link_at(v,c))
            for (unsigned k=0;k<v->spc;k++) {
                if (!get(&s,sector_of(v,c)+k,data) || fwrite(data,1,512,f)!=512) { ok=false; break; }
                sum=crc32(sum,data,512);
            }
        ok=ok && !fflush(f) && !fsync(fileno(f));
        if (fclose(f) || !ok || !(f=fopen(tmp,"rb"))) return false;
        uint32_t check=0;
        for (uint32_t i=0;i<n*v->spc;i++) {
            if (fread(data,1,512,f)!=512) { ok=false; break; }
            check=crc32(check,data,512);
        }
        ok=ok && check==sum && fgetc(f)==EOF && !ferror(f);
        if (fclose(f) || !ok || rename(tmp,path)) return false;
        ++*files;
    }
    return true;
}

// A repair only fills zero links. Preserve reserved bits, unused slots and
// FAT12 neighbours. Ambiguous or sector-straddling changes never qualify.
static void patch(const struct fa_volume *v,unsigned copy,uint32_t sector,uint8_t *out)
{
    uint32_t begin=sector*512;
    memcpy(out,v->fat[copy]+begin,512);
    for (uint32_t c=(begin*8+v->bits-1)/v->bits;c<v->limit && pos(v,c)<begin+512;c++) {
        if (c<2 || value(v,copy,c)) continue;
        uint32_t x=link_at(v,c);
        if (!x) continue;
        uint8_t *p=out+pos(v,c)-begin;
        if (v->bits==12 && c%2) x<<=4;
        for (unsigned i=0;i<(v->bits==32?4u:2u);i++) p[i]|=(uint8_t)(x>>(8*i));
    }
}

bool fa_compare(const struct fa_volume *a,const struct fa_volume *b)
{
    if (!a->complete || !b->complete || a->copies!=b->copies || a->size!=b->size ||
        memcmp(a->boot,b->boot,512) || a->result.dirs_crc!=b->result.dirs_crc) return false;
    for (unsigned i=0;i<a->copies;i++) if (memcmp(a->fat[i],b->fat[i],512*a->size)) return false;
    return true;
}

struct journal {
    char magic[8];
    uint32_t identity, dirs, size, checksum;
};
static uint32_t digest(const struct journal *h,const struct fa_volume *v)
{
    uint32_t c=crc32(0,(const uint8_t *)h,sizeof *h-4);
    c=crc32(c,v->boot,512);
    for (unsigned i=0;i<2;i++) c=crc32(c,v->fat[i],v->size*512);
    return c;
}

bool fa_backup(const struct fa_io *io,const struct fa_volume *v,const char *path)
{
    struct stat st;
    if (!v->eligible || io->legacy || !stat(path,&st) || errno!=ENOENT) return false;
    struct journal h={"NRFAT01",io->identity,v->result.dirs_crc,v->size,0};
    h.checksum=digest(&h,v);
    FILE *f=fopen(path,"wb");
    if (!f) return false;
    bool ok=fwrite(&h,1,sizeof h,f)==sizeof h && fwrite(v->boot,1,512,f)==512 &&
            fwrite(v->fat[0],512,v->size,f)==v->size && fwrite(v->fat[1],512,v->size,f)==v->size &&
            !fflush(f) && !fsync(fileno(f));
    return !fclose(f) && ok && fa_apply(io,v,path,false,true)==FA_DONE;
}

static bool read_backup(const struct fa_io *io,const struct fa_volume *live,
                        const char *path,struct fa_volume *old)
{
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    struct journal h;
    *old=*live;
    old->mark=NULL;
    old->fat[0]=old->fat[1]=NULL;
    bool ok=fread(&h,1,sizeof h,f)==sizeof h && !memcmp(h.magic,"NRFAT01",8) &&
        h.identity==io->identity && h.size==live->size && h.dirs==live->result.dirs_crc &&
        fread(old->boot,1,512,f)==512 && !memcmp(old->boot,live->boot,512);
    for (unsigned i=0;ok && i<2;i++) {
        old->fat[i]=malloc(h.size*512);
        ok=old->fat[i] && fread(old->fat[i],512,h.size,f)==h.size;
    }
    ok=ok && fgetc(f)==EOF && !ferror(f) && digest(&h,old)==h.checksum;
    if (fclose(f) || !ok) return false;
    // Re-derive allowed changes even when the backup checksum matches.
    bool changed=false;
    for (uint32_t c=0;c<old->limit;c++) {
        uint32_t a=value(old,0,c), b=value(old,1,c);
        if (a!=b) {
            if ((a && b) || !valid(old,c) || (old->bits==12 && pos(old,c)%512==511) ||
                !(live->mark[c]&USED)) return false;
            changed=true;
        }
        if (link_at(old,c)!=link_at(live,c)) return false;
    }
    return changed;
}

// Every changed sector must be exactly before or after, including on a
// subsequent run after power loss. Never erase an unexpected third state.
static bool write_checked(const struct fa_io *io,uint32_t lba,const uint8_t *before,
                          const uint8_t *after,uint8_t *buf)
{
    if (!io->read(lba,buf)) return false;
    if (!memcmp(buf,after,512)) return true;
    return !memcmp(buf,before,512) && io->write(lba,after) &&
           io->read(lba,buf) && !memcmp(buf,after,512);
}

static enum fa_state compare_plan(const struct fa_io *io,const struct fa_volume *live,
                                  const struct fa_volume *old,struct fa_plan *plan)
{
    uint8_t buf[512] __attribute__((aligned(4))), after[512] __attribute__((aligned(4)));
    if (!io->read(0,buf) || memcmp(buf,old->boot,512)) return FA_UNRELATED;
    for (uint32_t i=0;i<live->size*2;i++) {
        unsigned copy=i/live->size, j=i%live->size;
        const uint8_t *before=old->fat[copy]+512*j;
        patch(old,copy,j,after);
        if (!io->read(live->start+i,buf) || memcmp(buf,live->fat[copy]+512*j,512))
            return FA_UNRELATED;
        if (!memcmp(buf,before,512)) {
            if (memcmp(before,after,512)) ++plan->original;
        } else if (!memcmp(buf,after,512)) ++plan->repaired;
        else return FA_UNRELATED;
    }
    if (plan->original) return plan->repaired ? FA_INTERRUPTED : FA_ORIGINAL;
    return plan->repaired ? FA_REPAIRED : FA_UNRELATED;
}

static enum fa_state inspect(const struct fa_io *io,const struct fa_volume *live,
                             const char *path,struct fa_volume *old,struct fa_plan *plan)
{
    *plan=(struct fa_plan){0};
    if (io->legacy || !live->complete || !live->mirrored || live->clipped ||
        live->errors || live->conflict || live->result.lost || live->result.bad ||
        !read_backup(io,live,path,old)) return FA_UNRELATED;
    return compare_plan(io,live,old,plan);
}

enum fa_state fa_inspect(const struct fa_io *io,const struct fa_volume *live,
                         const char *path,struct fa_plan *plan)
{
    struct fa_volume old={0};
    enum fa_state state=inspect(io,live,path,&old,plan);
    fa_free(&old);
    return state;
}

enum fa_result fa_apply(const struct fa_io *io,const struct fa_volume *live,
                        const char *path,bool undo,bool preview)
{
    struct fa_volume old={0};
    struct fa_plan plan;
    enum fa_result result=FA_CONFLICT;
    if ((!preview && !io->write) || inspect(io,live,path,&old,&plan)==FA_UNRELATED ||
        !(undo?plan.repaired:plan.original)) goto done;
    if (preview) { result=FA_DONE; goto done; }
    uint8_t buf[512] __attribute__((aligned(4))), after[512] __attribute__((aligned(4)));
    uint32_t count=live->size*2;
    for (uint32_t i=0;i<count;i++) {
        unsigned copy=i/live->size, j=i%live->size;
        const uint8_t *before=live->fat[copy]+512*j;
        patch(&old,copy,j,after);
        const uint8_t *target=undo?old.fat[copy]+512*j:after;
        if (!memcmp(before,target,512)) continue;
        if (!write_checked(io,live->start+i,before,target,buf)) {
            bool reverted=true;
            for (uint32_t k=i+1;k>0;) {
                --k;
                unsigned a=k/live->size, b=k%live->size;
                patch(&old,a,b,after);
                const uint8_t *was=live->fat[a]+512*b;
                const uint8_t *want=undo?old.fat[a]+512*b:after;
                if (memcmp(was,want,512) && !write_checked(io,live->start+k,want,was,buf))
                    reverted=false;
            }
            result=reverted?FA_REVERTED:FA_PARTIAL;
            goto done;
        }
    }
    result=FA_DONE;
done:
    fa_free(&old);
    return result;
}
