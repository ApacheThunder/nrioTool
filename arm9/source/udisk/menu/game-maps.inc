// The stock game tables are outside the FAT volume. Formatting the volume
// leaves these blocks intact. Only a confirmed migration can clear old data.
enum { GAME_FIRST=0x300000/PAGE_SIZE, GAME_END=0x400000/PAGE_SIZE,
       GAME_PAGES=128, GAME_BYTES=GAME_PAGES*PAGE_RECORD_SIZE };
struct game_plan {
    uint32_t pages[2], count, primary, secondary, map, sectors, id;
};
static bool game_blank(const uint8_t *record)
{
    for (unsigned i=0;i<PAGE_RECORD_SIZE;i++) if (record[i]!=255) return false;
    return true;
}

static bool game_layout(struct game_plan *plan)
{
    struct nrio_fat_check fat;
    struct nrio_raw_info info;
    if (nrio_slot1_changed() || nrioTool_check_report_filesystem(&fat)!=NRIO_CART_FS_READY ||
        fat.read_errors || fat.rejected || fat.map_address<0xf00000 ||
        !nrio_srl_open(&info) || !udisk_legacy_geometry(info.sectors,GAME_PAGES) ||
        (plan->sectors && (info.sectors!=plan->sectors || info.nand_id!=plan->id)) ||
        nrio_recovery_pages_per_block()!=GAME_PAGES ||
        nrio_setup_target_for(&info)!=NRIO_SETUP_FORMAT) return false;
    plan->sectors=info.sectors;
    plan->id=info.nand_id;
    plan->map=fat.map_address;
    struct nrio_boot_rom primary=nrio_inspect_boot(NRIO_RAW_PRIMARY_TABLE,info.sectors);
    return primary.kind==NRIO_BOOT_PATCHED &&
        nrio_srl_format_check(NRIO_RAW_PRIMARY_TABLE,primary.address,primary.size,
                              GAME_FIRST*PAGE_SIZE,&plan->primary) &&
        nrio_srl_format_check(NRIO_RAW_SECONDARY_TABLE,0x80000,72*0x4000,
                              GAME_FIRST*PAGE_SIZE,&plan->secondary);
}

// Accept erased or reusable stock map slots for diagnosis. The repair can
// erase neither of those, only complete, independently verified NRIO blocks.
static enum nrio_map_status game_scan(struct game_plan *plan)
{
    struct nrio_raw_info info;
    if (!nrio_srl_open(&info)) return NRIO_MAP_ERROR;
    unsigned pages=nrio_recovery_pages_per_block();
    if ((pages!=64 && pages!=128) || info.sectors<0x4000) return NRIO_MAP_UNKNOWN;
    static uint8_t buf[PAGE_RECORD_SIZE] __attribute__((aligned(4)));
    plan->sectors=info.sectors;
    plan->id=info.nand_id;
    unsigned available=0;
    for (unsigned first=GAME_FIRST;first<GAME_END;first+=pages) {
        bool legacy=udisk_legacy_geometry(info.sectors,pages);
        bool reusable=true, ended=false;
        uint32_t tag=0;
        for (unsigned i=0;i<pages;i++) {
            if (nrio_slot1_changed() || !read_page(NULL,first+i,buf)) return NRIO_MAP_ERROR;
            if (legacy && !udisk_legacy_record(buf+PAGE_SIZE,first+i,info.sectors,&tag)) legacy=false;
            if (!reusable) continue;
            if (i%64==0) ended=false;
            if (game_blank(buf)) { ended=true; continue; }
            if (ended || i%64>=32 || !udisk_legacy_word(buf)) { reusable=false; continue; }
            bool lone=buf[PAGE_SIZE]!=255;
            for (unsigned j=PAGE_SIZE+1;j<PAGE_RECORD_SIZE;j++) if (buf[j]!=255) lone=false;
            if (lone) { reusable=false; continue; }
            for (unsigned j=0;j<PAGE_SIZE;j+=4) {
                uint32_t word=udisk_legacy_word(buf+j);
                if (!word) ended=true;
                else if (ended || word<pages*64*PAGE_SIZE || word%0x4000 ||
                         word/512+32>info.sectors) { reusable=false; break; }
            }
        }
        if (reusable) ++available;
        if (legacy && plan->count<2) plan->pages[plan->count++]=first;
    }
    if (available>=2) return NRIO_MAP_READY;
    if (plan->count+available<2) return available ? NRIO_MAP_READY : NRIO_MAP_UNKNOWN;
    plan->count=2-available;
    return NRIO_MAP_LEGACY;
}

static bool game_compare(uint32_t page, const uint8_t *saved)
{
    static uint8_t buf[PAGE_RECORD_SIZE] __attribute__((aligned(4)));
    for (unsigned i=0;i<GAME_PAGES;i++) {
        if (nrio_slot1_changed() || !read_page(NULL,page+i,buf)) return false;
        if (saved ? memcmp(buf,saved+i*PAGE_RECORD_SIZE,sizeof buf)!=0 : !game_blank(buf)) return false;
    }
    return true;
}

static bool game_backup(const char *dir, uint32_t page, const uint8_t *data, bool create)
{
    char path[80];
    snprintf(path,sizeof path,"%s/%08lX.bin",dir,(unsigned long)page*PAGE_SIZE);
    if (create) {
        FILE *out=fopen(path,"wb");
        if (!out) return false;
        bool ok=fwrite(data,1,GAME_BYTES,out)==GAME_BYTES;
        if (fclose(out) || !ok) return false;
    }
    FILE *in=fopen(path,"rb");
    if (!in) return false;
    static uint8_t buf[PAGE_RECORD_SIZE];
    bool ok=true;
    for (unsigned i=0;i<GAME_PAGES && ok;i++)
        ok=fread(buf,1,sizeof buf,in)==sizeof buf && !memcmp(buf,data+i*sizeof buf,sizeof buf);
    ok=ok && fgetc(in)==EOF && !ferror(in);
    return !fclose(in) && ok;
}

enum nrio_map_status nrio_game_maps(const char *root)
{
    struct game_plan plan={0},again={0};
    enum nrio_map_status status=game_scan(&plan);
    nrio_recovery_shutdown();
    if (!root || status!=NRIO_MAP_LEGACY) return status;
    if (strncmp(root,"sd:/",4) || strlen(root)>32) return NRIO_MAP_UNKNOWN;
    uint8_t *saved=malloc(plan.count*GAME_BYTES);
    char dir[48],prompt[224];
    status=NRIO_MAP_ERROR;
    if (!saved || !game_layout(&plan)) goto done;
    if (mkdir(root,0777) && errno!=EEXIST) goto done;
    for (unsigned i=0;;i++) {
        if (i==1000) goto done;
        snprintf(dir,sizeof dir,"%s/MAPS%03u",root,i);
        if (!mkdir(dir,0777)) break;
        if (errno!=EEXIST) goto done;
    }
    for (unsigned i=0;i<plan.count;i++) {
        uint8_t *data=saved+i*GAME_BYTES;
        uint32_t tag=0, page=plan.pages[i];
        for (unsigned j=0;j<GAME_PAGES;j++) {
            uint8_t *record=data+j*PAGE_RECORD_SIZE;
            if (nrio_slot1_changed() || !read_page(NULL,page+j,record) ||
                !udisk_legacy_record(record+PAGE_SIZE,page+j,plan.sectors,&tag)) goto done;
        }
        if (!game_compare(page,data) || !game_backup(dir,page,data,true)) goto done;
    }
    nrio_recovery_shutdown();
    snprintf(prompt,sizeof prompt,"!Clear legacy data?\nGame map blocks\t%lu\n"
             "Keeps current files and saves.\nBoot firmware stays in place.\n"
             "#Verified SD backup\n%s\nKeep power connected.",(unsigned long)plan.count,dir);
    if (!nrio_udisk_confirm("Prepare game maps",prompt,"L + R + A   Clear")) {
        status=NRIO_MAP_CANCEL;
        goto done;
    }
    OperationPage(false,"Preparing game maps","Rechecking backups and cart.\nClearing verified old blocks.\nChecking game map space.","Keep power connected",NULL);
    if (!game_layout(&again) || again.id!=plan.id || again.sectors!=plan.sectors ||
        again.map!=plan.map || again.primary!=plan.primary ||
        again.secondary!=plan.secondary) goto done;
    for (unsigned i=0;i<plan.count;i++)
        if (!game_backup(dir,plan.pages[i],saved+i*GAME_BYTES,false) ||
            !game_compare(plan.pages[i],saved+i*GAME_BYTES)) goto done;
    for (unsigned i=0;i<plan.count;i++) {
        uint32_t page=plan.pages[i];
        if (nrio_slot1_changed() || !game_compare(page,saved+i*GAME_BYTES) ||
            !erase_block(NULL,page) || !game_compare(page,NULL)) goto done;
    }
    nrio_recovery_shutdown();
    status=game_scan(&again);
done:
    nrio_recovery_shutdown();
    free(saved);
    return status;
}
