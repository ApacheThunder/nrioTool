// A single allocated file pins the padding in the FTL. Never borrow an
// erased block from the free list or persist a physical address between boots.
static unsigned padding_entries(const uint8_t *header, uint32_t bytes)
{
    unsigned exponent = header[0x14];
    uint32_t used;
    memcpy(&used,header+0x80,sizeof used);
    // The capacity describes the cartridge, not the end of game data.
    // Do not fill in bytes that the header still declares in use.
    if (exponent > 12 || used < BANK_CHUNK || used > bytes) return 0;
    unsigned entries = (128u * 1024 / BANK_CHUNK) << exponent;
    return entries <= XULU_MAP_MAX && entries > (bytes-1)/BANK_CHUNK+1 ? entries : 0;
}

// This runs before direct NAND access. A successful creation requires a
// fresh FAT walk because even writing an unrelated file can move ROM data.
static bool padding_lba(nrio_launch_read read, void *disk, uint32_t *lba, bool *created)
{
    struct stat st;
    if (stat(XULU_PAD_PATH,&st)) {
        if (errno!=ENOENT || *created) return false;
        uint8_t *data=malloc(BANK_CHUNK);
        if (!data) return false;
        memset(data,0xff,BANK_CHUNK);
        *created=xulu_write_fix(XULU_PAD_PATH,data,BANK_CHUNK);
        free(data);
        return false;
    }
    if (!S_ISREG(st.st_mode) || st.st_size!=BANK_CHUNK || !st.st_ino) return false;
    uint32_t chunks[4];
    struct xulu_native_map part;
    if (xulu_collect_rom_lbas(read,disk,st.st_ino,BANK_CHUNK,chunks,4,&part)!=NRIO_LAUNCH_CHAIN_OK ||
        !part.entries || part.chain.visited!=1) return false;
    *lba=chunks[0];
    return true;
}

static bool erased_suffix(uint32_t address, unsigned from)
{
    static uint32_t page[512];
    uint32_t spare[16];
    nrio_cached_logical_page=UINT32_MAX;
    for (unsigned at=from & ~2047u; at<BANK_CHUNK; at+=2048) {
        if (!read_slot_page(NULL,address+at,page,spare)) return false;
        const uint8_t *s=(const uint8_t *)spare;
        if ((s[0]!=0x55 && s[2]!=0x55) || (s[1]!=0xaa && s[3]!=0xaa)) return false;
        for (unsigned j=0;j<4;j++)
            if (nrio_check_sector((uint8_t *)(page+128*j),s+16*j)) return false;
        for (unsigned j=from>at?from-at:0;j<2048;j++)
            if (((uint8_t *)page)[j]!=0xff) return false;
    }
    return true;
}

// No split or unaligned candidate is accepted. Check every sector and
// all eight physical pages. Failure leaves the original file map available.
static uint32_t padding_address(uint32_t lba)
{
    struct xulu_native_map part={.entries=1};
    uint32_t address=lba;
    if (xulu_resolve_rom_map(physical_sector,NULL,NULL,&address,&part)!=NRIO_LAUNCH_CHAIN_OK ||
        !address || !erased_suffix(address,0)) return 0;
    return address;
}

// A copied XULUPAD.BIN may be missing, damaged or split across physical
// blocks. Reuse only complete, already mapped game chunks with verified
// erased data. Never use the unused suffix of an allocation or a free row.
static uint32_t padding_from_game(const uint32_t *map, unsigned complete)
{
    // Probe both ends and a bounded sample of the ROM to avoid a full scan.
    for (unsigned n=0; n<128 && n<complete && !nrio_bus_fault; ++n) {
        unsigned i = n<32 ? complete-1-n : n<64 ? n-32 :
                     (unsigned)(((uint64_t)(n-64)*complete)/64);
        uint32_t address=map[i];
        if (address && address!=UINT32_MAX && !(address%(uint32_t)BANK_CHUNK) &&
            erased_suffix(address,0) && !nrio_bus_fault && erased_suffix(address,0))
            return address;
    }
    return 0;
}
