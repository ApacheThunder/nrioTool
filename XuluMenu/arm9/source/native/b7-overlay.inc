// Optional, immutable XOV1 sidecar. Resolve FAT addresses on the mounted
// driver before direct NAND access. Never publish a partially verified map.
enum { XOV_LIMIT=640, XOV_WORDS=BANK_CHUNK/4 };
static bool xov_crc(nrio_launch_read read, void *disk, uint32_t lba,
                    uint32_t *buf, uint32_t expected)
{
    for (unsigned i=0;i<BANK_CHUNK/512;i++)
        if (!read(disk,lba+i,(uint8_t *)(buf+128*i))) return false;
    return crc32(0,(const uint8_t *)buf,BANK_CHUNK)==expected;
}

static bool xov_allowed(const uint32_t *h, uint32_t index, uint32_t bytes)
{
    if (index<2 || index>=bytes/BANK_CHUNK || index>=32765) return false;
    const uint32_t start=index*BANK_CHUNK;
    // Staged executables and the bank worker must agree with the original.
    for (unsigned i=0;i<4;i++) {
        unsigned at=(i<2?0x20:0x1c0)/4+(i%2)*4;
        if (i==2 && !((h[4]>>16)&3)) break;
        uint32_t pos=h[at], len=h[at+3];
        if (len && pos<start+BANK_CHUNK && (pos>=start || len>start-pos)) return false;
    }
    uint32_t arm7=h[12]/BANK_CHUNK;
    return !arm7 || index<arm7 || index-arm7>=15;
}

static bool xov_apply(const char *path, nrio_launch_read read, void *disk,
                      const uint32_t *header, uint32_t bytes, uint32_t *map,
                      uint32_t *chain)
{
    char name[256];
    struct stat st;
    size_t n=strlen(path);
    if (n<5 || n>=sizeof name || path[n-4]!='.') return false;
    memcpy(name,path,n-4);
    memcpy(name+n-4,".XOV",5);
    if (stat(name,&st)) return errno==ENOENT;
    if (!S_ISREG(st.st_mode) || !st.st_ino || st.st_size<2*BANK_CHUNK ||
        st.st_size>(XOV_LIMIT+1)*BANK_CHUNK || st.st_size%BANK_CHUNK) return false;
    unsigned count=st.st_size/BANK_CHUNK-1;
    struct xulu_native_map part;
    // Allow up to three unused chunks in a final 64 KiB FAT cluster.
    uint32_t *meta=malloc(2*BANK_CHUNK+(count+4)*4);
    if (!meta) return false;
    uint32_t *buf=meta+XOV_WORDS, *lbas=buf+XOV_WORDS;
    bool ok=false;
    if (xulu_collect_rom_lbas(read,disk,st.st_ino,st.st_size,lbas,count+4,&part)
            !=NRIO_LAUNCH_CHAIN_OK || part.entries<count+1) goto done;
    for (unsigned i=0;i<BANK_CHUNK/512;i++)
        if (!read(disk,lbas[0]+i,(uint8_t *)(meta+128*i))) goto done;
    if (meta[0]!=0x31564f58 || meta[1]!=bytes || meta[2]!=count ||
        meta[3]!=crc32(0,(const uint8_t *)header,512) ||
        meta[XOV_WORDS-1]!=crc32(0,(const uint8_t *)meta,BANK_CHUNK-4)) goto done;
    uint32_t prev=0;
    for (unsigned i=0;i<count;i++) {
        const uint32_t *row=meta+4+3*i;
        unsigned index=row[0];
        if (index<=prev || !xov_allowed(header,index,bytes) ||
            !xov_crc(read,disk,map[index],buf,row[1]) ||
            !xov_crc(read,disk,lbas[i+1],buf,row[2])) goto done;
        prev=index;
    }
    for (unsigned i=0;i<count;i++) map[meta[4+3*i]]=lbas[i+1];
    *chain ^= meta[XOV_WORDS-1] ^ b7_hash(lbas,(count+1)*4);
    ok=true;
done:
    free(meta);
    return ok;
}
