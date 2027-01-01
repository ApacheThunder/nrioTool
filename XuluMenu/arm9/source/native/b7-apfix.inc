// Never modify the original ROM. Runtime records use a separate DS path.
#ifdef XULU_MENU
#include "../cheats.h"
#endif
#include "../../../data/apfix.h"

static unsigned ap16(const uint8_t *p) { return p[0] | (unsigned)p[1]<<8; }
static unsigned ap32(const uint8_t *p) { return ap16(p) | ap16(p+2)<<16; }

#ifdef XULU_MENU
// Keep the opaque helper at its original address. It cannot be moved to
// the ARM7 runtime page. Only the pinned build-time index can
// request this layout. Ordinary cheats never gain high-memory access.
static void ap_stage_helper(const char *path, const uint8_t *data, unsigned bytes)
{
    if (bytes!=120 || ap32(data)!=0x520009f8 || ap32(data+8)!=0x020009f8 ||
        ap32(data+24)!=0x023ff100 || ap32(data+32)!=0xe23ff104 ||
        ap32(data+36)!=72 || !ar_runtime_data(path,data,24)) return;
    if (ar_selected.site!=0xf4) {
        ar_selected.count=0;
        return;
    }
    uint8_t *storage=(uint8_t *)&ar_selected.line[AR_HELPER_SLOT];
    memcpy(storage,data+28,4);
    memcpy(storage+4,data+40,72);
    ar_selected.line[AR_HELPER_SLOT-1]=(struct ar_line){AR_HELPER_TAG,76};
}
#endif

// Pass one collects unique sorted chunks. Pass two applies records in file
// order, including overlaps and records straddling a 16 KiB boundary.
static bool ap_records(const uint8_t *p, unsigned n, const uint32_t *h, uint32_t bytes,
                       unsigned *keys, unsigned *count, uint8_t *out, struct xov_policy policy)
{
    unsigned start=h[8], len=h[11], end=h[12], budget=XOV_LIMIT*BANK_CHUNK;
    if (start<512 || !len || end>bytes || start>end || len>end-start ||
        n<8 || memcmp(p,"PATCH",5) || memcmp(p+n-3,"EOF",3)) return false;
    for (unsigned i=5;i<n-3;) {
        if (n-i<8 || !memcmp(p+i,"EOF",3)) return false;
        unsigned at=(unsigned)p[i]<<16 | p[i+1]<<8 | p[i+2];
        unsigned left=p[i+3]<<8 | p[i+4];
        i+=5;
        bool run=!left;
        if (run) {
            if (n-i<6) return false;
            left=p[i]<<8 | p[i+1];
            i+=2;
        }
        if (!left || left>budget || (!run && left>n-3-i) ||
            at<start+len || at>end || left>end-at) return false;
        budget-=left;
        while (left) {
            unsigned index=at/BANK_CHUNK, col=at%BANK_CHUNK, take=BANK_CHUNK-col;
            if (take>left) take=left;
            unsigned lo,hi;
            if (!xov_window(h,index,bytes,policy,&lo,&hi) || col<lo || col+take>hi) return false;
            unsigned j=0;
            while (j<*count && keys[j]<index) j++;
            if (j==*count || keys[j]!=index) {
                if (out || *count>=XOV_LIMIT) return false;
                memmove(keys+j+1,keys+j,(*count-j)*sizeof(*keys));
                keys[j]=index;
                ++*count;
            }
            if (out) {
                uint8_t *dst=out+(j+1)*BANK_CHUNK+col;
                if (run) memset(dst,p[i],take);
                else memcpy(dst,p+i,take);
            }
            if (!run) i+=take;
            at+=take;
            left-=take;
        }
        if (run) i++;
    }
    return *count!=0;
}

// Return a cache path only after validation and readback. An unsupported
// entry takes the ordinary unmodified route. I/O failures stop launch.
static bool ap_prepare(const char *path, unsigned bytes, char cache[32], struct xov_policy policy)
{
    char name[264];
    size_t n=strlen(path);
    struct stat st;
    if (n<5 || n>=256 || path[n-4]!='.') return false;
    memcpy(name,path,n-4);
    memcpy(name+n-4,".XOV",5);
    if (!stat(name,&st)) return true;
    if (errno!=ENOENT) return false;
    memcpy(name+n-4,".NOAP",6);
    if (!stat(name,&st)) return true;
    if (errno!=ENOENT) return false;

    uint32_t h[128];
    FILE *rom=fopen(path,"rb");
    if (!rom) return false;
    uint8_t *raw=malloc(AP_BYTES), *image=NULL;
    unsigned *keys=NULL, count=0, size=0;
    bool ok=false;
    uLongf length=AP_BYTES;
    if (!raw || fread(h,1,512,rom)!=512 ||
        uncompress(raw,&length,ap_blob,sizeof ap_blob)!=Z_OK || length!=AP_BYTES ||
        memcmp(raw,".PCK",4) || ap32(raw+4)>(AP_BYTES-16)/16) goto done;
    const uint8_t *entry=NULL, *fallback=NULL;
    for (unsigned i=0;i<ap32(raw+4);i++) {
        const uint8_t *row=raw+16+i*16;
        if (memcmp(row,h+3,4)) continue;
        if (ap16(row+4)==0xffff && row[14]==1 && ap_layout(i) &&
            ap_layout(i)==ap16((uint8_t *)h+350)) fallback=row;
        if (!memcmp(row+4,(uint8_t *)h+350,2)) {
            if (entry) goto done;
            entry=row;
        }
    }
    if (!entry) entry=fallback;
    if (!entry) { ok=true; goto done; }
    unsigned pos=ap32(entry+6), len=ap32(entry+10);
    if (pos>AP_BYTES || len>AP_BYTES-pos) goto done;
    if (entry[14]) {
#ifdef XULU_MENU
        if (entry[14]==1 && !entry[15] && !policy.native_dsi && !policy.banked &&
            bytes<=0x10000000 && !ar_native && !ar_selected.count) {
            unsigned known=ap_layout((entry-raw-16)/16);
            if (known && known==ap16((uint8_t *)h+350))
                ap_stage_helper(path,raw+pos,len);
            else if (ap16(entry+4)!=0xffff)
                ar_runtime_data(path,raw+pos,len);
        }
#endif
        ok=true;
        goto done;
    }
    keys=malloc(XOV_LIMIT*sizeof(*keys));
    if (!keys) goto done;
    if (!ap_records(raw+pos,len,h,bytes,keys,&count,NULL,policy)) { ok=true; goto done; }
    image=malloc((count+1)*BANK_CHUNK);
    if (!image) goto done;
    memset(image,0,BANK_CHUNK);
    uint32_t *meta=(uint32_t *)image;
    meta[0]=0x31564f58;
    meta[1]=bytes;
    meta[3]=crc32(0,(uint8_t *)h,512);
    for (unsigned i=0;i<count;i++) {
        uint8_t *blk=image+(i+1)*BANK_CHUNK;
        if (fseek(rom,keys[i]*BANK_CHUNK,SEEK_SET) || fread(blk,1,BANK_CHUNK,rom)!=BANK_CHUNK) goto done;
        meta[5+i*3]=crc32(0,blk,BANK_CHUNK);
    }
    if (!ap_records(raw+pos,len,h,bytes,keys,&count,image,policy)) goto done;
    for (unsigned i=0;i<count;i++) {
        uint8_t *blk=image+(i+1)*BANK_CHUNK;
        uint32_t before=meta[5+i*3], after=crc32(0,blk,BANK_CHUNK);
        if (before==after) continue;
        unsigned j=meta[2]++;
        meta[4+j*3]=keys[i];
        meta[5+j*3]=before;
        meta[6+j*3]=after;
        if (i!=j) memcpy(image+(j+1)*BANK_CHUNK,blk,BANK_CHUNK);
    }
    if (meta[2]) {
        memset(meta+4+3*meta[2],0,(count-meta[2])*12);
        meta[XOV_WORDS-1]=crc32(0,image,BANK_CHUNK-4);
        size=(meta[2]+1)*BANK_CHUNK;
    }
    ok=true;
done:
    free(keys);
    free(raw);
    if (fclose(rom)) ok=false;
    if (ok && size) {
        snprintf(cache,32,"fat:/DSYSTEM/%08lX.XOV",(unsigned long)b7_hash(image,size));
        ok=xulu_write_fix(cache,image,size);
    }
    free(image);
    return ok;
}
