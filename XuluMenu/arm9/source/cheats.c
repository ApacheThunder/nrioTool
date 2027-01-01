#ifdef XULU_MENU
#include "cheats.h"
#include "twl-launch.h"
#include <stdio.h>
#include <stddef.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "native/compact-stdio.h"

struct ar_list ar_selected;
uint32_t ar_native;
struct identity { uint32_t id,crc; };
struct choices {
    uint32_t magic;
    struct identity game;
    uint32_t digest;
    uint8_t flags[AR_ITEMS/8];
    uint32_t check;
};
enum { MAGIC=0x31524158 };
extern bool xulu_store_ar(const char *, const uint8_t *, unsigned);
static uint32_t word(const uint8_t *p) {
    uint32_t v;
    memcpy(&v,p,4);
    return v;
}
static bool game_id(const char *path,struct identity *id) {
    uint8_t h[512];
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    bool ok=fread(h,1,512,f)==512 && (h[18]==0 || h[18]==2);
    if (fclose(f) || !ok) return false;
    id->id=word(h+12);
    id->crc=~(uint32_t)crc32(0,h,512);
    return true;
}

// Only accept the SDK startup that installs the ARM-state IRQ handler
// from a literal. Confirm the relocated code and all main RAM ranges.
static bool profile(const char *path,struct ar_list *out) {
    const uint32_t base=0x02380000;
    uint32_t h[16],arm[128],table[24];
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    bool ok=false;
    if (fread(h,1,sizeof h,f)!=sizeof h || h[13]!=base || h[14]!=base ||
        h[15]<512 || h[15]>AR_BASE-base || h[10]<0x02000000 || h[10]>=base ||
        h[11]>base-h[10] || h[12]>0x10000000 || fseek(f,h[12],SEEK_SET) ||
        fread(arm,1,sizeof arm,f)!=sizeof arm) goto done;
    static const uint32_t pattern[]={0xe59f1034,0xe59f0034,0xe5810000,0xe59f1030,0xe59fe030,0xe12fff11};
    // SDK5 has two 16-byte records, each with an explicit BSS address.
    static const uint32_t sdk5[]={0xe59f1070,0xe59f0070,0xe5810000,0xe59f106c,0xe4910004};
    static const uint32_t shifted[]={0xe59f1078,0xe59f0078,0xe5810000,0xe59f1074,0xe4910004};
    for (unsigned i=15;i<127;++i) {
        if (arm[i]!=0x0380fffc) continue;
        // Extended native startup inserts a halfword pointer before the IRQ pair.
        bool extended=ar_native && h[15]==0x2af18 && i==104 &&
            arm[i-2]==base+0x600 && arm[i-1]==0x02fffdf6 && arm[i+1]==0x037fbdb0 &&
            !memcmp(arm+i-32,shifted,sizeof shifted);
        bool newer=extended || (i>=30 && !memcmp(arm+i-30,sdk5,sizeof sdk5));
        if (!newer && memcmp(arm+i-15,pattern,sizeof pattern)) continue;
        unsigned stride=newer?4:3;
        uint32_t desc=arm[i-(extended?2:1)],handler=arm[i+1];
        if (desc<base || desc>base+h[15]-12 || (desc|handler)&3 ||
            fseek(f,h[12]+desc-base,SEEK_SET) || fread(table,4,3,f)!=3) break;
        uint32_t first=table[0],end=table[1],source=table[2];
        if (extended && (end!=base+h[15] || first!=end-32 || source!=base+0x670)) break;
        if (first<base || end>base+h[15] || end<=first || end-first>sizeof table ||
            (end-first)%(4*stride) || source<base || source>first ||
            fseek(f,h[12]+first-base,SEEK_SET) || fread(table,1,end-first,f)!=end-first) break;
        bool found=false;
        for (unsigned t=0;t<(end-first)/4;t+=stride) {
            uint32_t dest=table[t],n=table[t+1];
            uint32_t bss=newer?table[t+2]:dest+n, zero=table[t+stride-1];
            if (n>first-source || zero>0x400000 || dest>0x08000000 || bss>0x08000000) goto done;
            source+=n;
            if (dest==0x037f8000 && handler>=dest && handler-dest<n) found=true;
            for (int clear=0;clear<2;clear++) {
                uint32_t start=clear?bss:dest, size=clear?zero:n;
                if (size && start>=0x02000000 && start<0x03000000) {
                    uint32_t a=0x02000000+(start&0x3fffff);
                    if (a>AR_BASE || size>AR_BASE-a) goto done;
                }
            }
        }
        if (found && source==first) {
            out->site=(i+1)*4;
            out->original=handler;
            ok=true;
        }
        break;
    }
done:
    return fclose(f)==0 && ok;
}

// Bound the amount of work performed on one VBlank. Reject a whole
// selection if a line would require an unsupported operation.
static const char *problem(const struct ar_line *p,unsigned n,unsigned *cost) {
    if (!n || n>AR_LINES) return "Code exceeds 128 lines";
    unsigned repeat=1,depth=0,loop_depth=0;
    bool looping=false;
    for (unsigned i=0;i<n;i++) {
        uint32_t op=p[i].op, v=p[i].value, t=op>>28, d=op>>24, a=op&0xfffffff;
        *cost+=repeat;
        if ((t<=2 || t==11 || t>=14) && a>=0x02380000) return "Address outside game RAM";
        if (t>=3 && t<=10) {
            if (a && !(a>=0x02000000 && a<0x02380000) &&
                !(t>=7 && (a==0x04000100 || a==0x04000130 || a==0x04000136 || a==0x027fffa8))) return "Unsupported condition address";
            ++depth;
        } else if (t==11 && v) return "Unsupported pointer command";
        else if (t==12) {
            if (a) return "Unsupported C-type command";
            if (v>=256 || looping) return "Nested or excessive loop";
            looping=true;
            repeat=v+1;
            loop_depth=depth;
        } else if (t==13) {
            if ((op&0xffffff) || d>0xdc || (d<=0xd2 && v)) return "Unsupported register command";
            if (d==0xd0 && depth) --depth;
            if (d==0xd1 || d==0xd2) {
                if (looping && depth!=loop_depth) return "Unbalanced loop conditions";
                looping=false;
                repeat=1;
                if (d==0xd2) depth=0;
            }
        } else if (t>=14) {
            if (!v || v>512) return "Invalid block size";
            *cost+=repeat*v;
            if (t==14) {
                if ((v+7)/8>n-i-1) return "Incomplete block data";
                i+=(v+7)/8;
            }
        }
        if (*cost>1024) return "Too much work per frame";
    }
    return looping?"Missing end of loop":NULL;
}
static void finish(struct ar_catalog *c) {
    struct ar_item *item=&c->item[c->count-1];
    item->length=c->used-item->start;
    unsigned cost=0;
    item->reason=problem(c->pool+item->start,item->length,&cost);
    item->supported=!item->reason;
}
static void label(char *dst,size_t cap,const char *src) {
    while (*src && cap>1) {
        *dst++=(unsigned char)*src<32?' ':*src;
        ++src; --cap;
    }
    *dst=0;
}
// R4 index uses the four-byte game code and the non-inverted running
// CRC of the first 512 bytes. Read only the matching record.
static bool record(const uint8_t *b,unsigned n,struct ar_catalog *c) {
    const uint8_t *end=memchr(b,0,n);
    if (!end) return false;
    unsigned pos=(end-b+4)&~3u;
    if (pos+36>n) return false;
    unsigned entries=word(b+pos)&0xfffffff, left=0, exclusive=0, folder_id=0;
    pos+=36;
    const char *folder="";
    while (entries--) {
        if (pos+4>n) return false;
        unsigned flags=word(b+pos),size=flags&0xffffff;
        pos+=4;
        bool group=(flags>>28)&1;
        if (!group && size>(n-pos)/4) return false;
        unsigned last=group?n:pos+size*4;
        const char *name=(const char *)b+pos;
        end=memchr(name,0,last-pos);
        if (!end) return false;
        const char *note=(const char *)end+1;
        end=memchr(note,0,last-(end+1-b));
        if (!end) return false;
        pos=(end-b+4)&~3u;
        if (group) {
            if (left || size>entries) return false;
            folder=name; left=size; folder_id=c->count+1;
            exclusive=(flags>>24)==0x11?c->count+1:0;
            continue;
        }
        if (pos+4>last || c->count==AR_ITEMS) return false;
        unsigned words=word(b+pos);
        pos+=4;
        if (words>(last-pos)/4 || words%2 || words/2>AR_POOL-c->used) return false;
        if (words) {
            struct ar_item *it=&c->item[c->count++];
            label(it->title,sizeof it->title,name);
            label(it->note,sizeof it->note,note);
            if (left) {
                label(it->group,sizeof it->group,folder);
                it->exclusive=exclusive;
                it->folder=folder_id;
            }
            it->start=c->used;
            memcpy(c->pool+c->used,b+pos,words*4);
            c->used+=words/2;
            finish(c);
        }
        if (left) --left;
        pos=last;
    }
    return c->count && !left;
}
static const char *database(FILE *f,struct identity id,struct ar_catalog *c) {
    uint8_t row[16];
    const char *bad="Invalid cheat database";
    if (fread(row,1,12,f)!=12 || memcmp(row,"R4 CheatCode",12) || fseek(f,0,SEEK_END)) return bad;
    long length=ftell(f);
    if (length<288 || fseek(f,256,SEEK_SET)) return bad;
    for (unsigned i=0;i<65536;i++) {
        if (fread(row,1,16,f)!=16 || word(row+12)) return bad;
        uint32_t start=word(row+8);
        if (!start) return "No codes for this version";
        if (word(row)!=id.id || word(row+4)!=id.crc) continue;
        if (start<288+i*16 || fread(row,1,16,f)!=16 || word(row+12)) return bad;
        uint32_t end=word(row+8);
        if (!end) end=length;
        if (end<=start || end>(uint32_t)length || fseek(f,start,SEEK_SET)) return bad;
        if (end-start>524288) return "Game list exceeds 512 KiB";
        uint8_t *b=malloc(end-start);
        if (!b) return "Not enough memory";
        bool ok=fread(b,1,end-start,f)==end-start && record(b,end-start,c);
        free(b);
        return ok?NULL:"Invalid or oversized list";
    }
    return bad;
}
// A packed runtime record is separate from XOV. Only accept conditional
// fixed-address RAM operations, with no inline programs or computed targets.
// Do not replace selected codes or splice a partial record into their list.
bool ar_runtime_data(const char *rom,const uint8_t *payload,unsigned bytes)
{
    if (ar_native || ar_selected.count || !payload || !bytes ||
        bytes%sizeof(struct ar_line) || bytes>sizeof ar_selected.line) return false;
    unsigned count=bytes/sizeof(struct ar_line), cost=0;
    bool guarded=false, wrote=false;
    for (unsigned i=0; i<count; ++i) {
        uint32_t op=word(payload+i*8), value=word(payload+i*8+4);
        unsigned addr=op&0x0fffffff, type=op>>28;
        if (op==0xd2000000 && !value) {
            if (!guarded || !wrote) return false;
            guarded=wrote=false;
            continue;
        }
        if (type!=5 && type!=7 && type>2) return false;
        unsigned width=type==2 ? 1 : (type==1 || type==7 ? 2 : 4);
        bool input=type==7 && (addr==0x04000100 || addr==0x04000130 || addr==0x04000136 || addr==0x027fffa8);
        if (!input && (addr<0x02000000 || addr>0x02380000-width || addr%width)) return false;
        if (type>=5) guarded=true;
        else if (!guarded) return false;
        else wrote=true;
    }
    if (guarded || !profile(rom,&ar_selected)) return false;
    ar_selected.line[AR_HELPER_SLOT-1]=(struct ar_line){0,0};
    memcpy(ar_selected.line,payload,bytes);
    if (problem(ar_selected.line,count,&cost)) return false;
    ar_selected.count=count;
    return true;
}

static uint32_t digest(const struct ar_catalog *cat) {
    uint32_t sum=crc32(0,(const uint8_t *)cat->pool,cat->used*sizeof(struct ar_line));
    for (unsigned i=0;i<cat->count;i++)
        sum=crc32(sum,(const uint8_t *)&cat->item[i],offsetof(struct ar_item,enabled));
    // Native mode formerly used manually authored lists. Do not auto-enable
    // database codes from a previous text selection, even with identical labels.
    return ar_native ? crc32(sum,(const uint8_t *)"DSi-R4",6) : sum;
}
static void cfg_path(char *path,struct identity id) {
    snprintf(path,64,"fat:/DSYSTEM/%s%08lX.CFG",ar_native?"AT":"AR",(unsigned long)id.crc);
}
static bool saved(struct identity id,struct choices *sel) {
    char path[64];
    cfg_path(path,id);
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    bool ok=fread(sel,1,sizeof *sel,f)==sizeof *sel && fgetc(f)==EOF && !ferror(f);
    if (fclose(f) || !ok || sel->magic!=MAGIC || sel->game.id!=id.id ||
        sel->game.crc!=id.crc || sel->check!=crc32(0,(const uint8_t *)sel,sizeof *sel-4)) {
        errno=EINVAL;
        return false;
    }
    return true;
}
const char *ar_catalog_open(const char *rom,struct ar_catalog *c) {
    memset(c,0,sizeof *c);
    struct identity id;
    if (!game_id(rom,&id)) return "Cannot read game header";
    // Shared read-only catalog. Only the per-title selection is writable.
    FILE *f=fopen("fat:/DSYSTEM/usercheat.dat","rb");
    if (!f && errno==ENOENT) f=fopen("fat:/DSYSTEM/usrcheat.dat","rb");
    if (!f) return errno==ENOENT?"Cheat database missing":"Cannot read cheat database";
    const char *error=database(f,id,c);
    if (fclose(f) || error) return error?error:"Cheat read failed";
    struct choices sel;
    if (saved(id,&sel) && sel.digest==digest(c))
        for (unsigned i=0;i<c->count;i++)
            c->item[i].enabled=c->item[i].supported && ((sel.flags[i/8]>>(i%8))&1);
    return NULL;
}
void ar_toggle(struct ar_catalog *c,unsigned index) {
    if (index>=c->count || !c->item[index].supported) return;
    struct ar_item *it=&c->item[index];
    bool on=!it->enabled;
    if (on && it->exclusive)
        for (unsigned i=0;i<c->count;i++) if (c->item[i].exclusive==it->exclusive) c->item[i].enabled=false;
    it->enabled=on;
}
unsigned ar_total(const struct ar_catalog *c) {
    unsigned total=0;
    for (unsigned i=0;i<c->count;i++) if (c->item[i].enabled) total+=c->item[i].length+1;
    return total;
}
static const char *compile(const struct ar_catalog *c,struct ar_list *list) {
    list->count=0;
    unsigned cost=0;
    for (unsigned i=0;i<c->count;i++) {
        const struct ar_item *it=&c->item[i];
        if (!it->enabled) continue;
        if (it->length+1+list->count>AR_LINES) return "Over 128 lines. Disable codes.";
        if (problem(c->pool+it->start,it->length,&cost) || ++cost>1024)
            return "Too much work per frame";
        memcpy(list->line+list->count,c->pool+it->start,it->length*sizeof(struct ar_line));
        list->count+=it->length;
        list->line[list->count++]=(struct ar_line){0xd2000000,0};
    }
    return NULL;
}
const char *ar_save_choices(const char *rom,const struct ar_catalog *c) {
    struct choices sel={.magic=MAGIC};
    if (!game_id(rom,&sel.game)) return "Cannot read game header";
    static struct ar_list test;
    const char *err=compile(c,&test);
    if (err) return err;
    if (test.count && !profile(rom,&test)) return "Unsupported ARM7 layout";
    sel.digest=digest(c);
    for (unsigned i=0;i<c->count;i++) if (c->item[i].enabled) sel.flags[i/8]|=1u<<(i%8);
    sel.check=crc32(0,(const uint8_t *)&sel,sizeof sel-4);
    char path[64]; cfg_path(path,sel.game);
    struct choices old;
    errno=0;
    if (!saved(sel.game,&old) && errno!=ENOENT) return "Check existing AR settings";
    bool prior=xulu_browser_writes(true);
    bool ok=xulu_store_ar(path,(const uint8_t *)&sel,sizeof sel);
    xulu_browser_writes(prior);
    return ok?NULL:"Could not save AR choices";
}
const char *ar_prepare(const char *rom) {
    memset(&ar_selected,0,sizeof ar_selected);
    struct identity id;
    struct choices sel;
    if (!game_id(rom,&id) || !saved(id,&sel)) return NULL;
    unsigned i=0;
    while (i<sizeof sel.flags && !sel.flags[i]) i++;
    if (i==sizeof sel.flags) return NULL;
    struct ar_catalog *c=malloc(sizeof *c);
    if (!c) return "Not enough memory for codes";
    const char *error=ar_catalog_open(rom,c);
    if (!error && sel.digest==digest(c)) error=compile(c,&ar_selected);
    free(c);
    if (!error && ar_selected.count && !profile(rom,&ar_selected)) error="Unsupported ARM7 layout";
    if (error || !ar_selected.count) {
        ar_selected.count=0;
        return error?error:"Check AR codes in Game Info";
    }
    return NULL;
}
#endif
