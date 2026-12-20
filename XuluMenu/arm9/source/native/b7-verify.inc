enum b7_scan { B7_AUTO, B7_MANUAL, B7_AFTER_FIX, B7_SPLITS };

static bool verify_repairs(uint32_t *map, uint32_t *copies, struct xulu_native_map *fix,
                           struct b7_key key, enum b7_scan force, bool *refresh, bool can_store,
                           struct b7_plan *plan, struct b7_cache **carry)
{
    key.fix_map = b7_hash(copies, fix->entries * sizeof(*copies));
    // Resolve each candidate independently. Never read a split copy or let
    // unusable padding disqualify a different, verified copy.
    unsigned usable = 0;
    for (unsigned i=0; i<fix->entries; ++i) {
        uint32_t addr = copies[i];
        struct xulu_native_map part = {.entries=1};
        if (xulu_resolve_rom_map(physical_sector, equal_pending_pages, NULL, &addr, &part)
            == NRIO_LAUNCH_CHAIN_OK) copies[usable++] = addr;
        else if (part.failure != XULU_MAP_SPLIT) {
            printf("FIX map error %u at %u\n", (unsigned)part.failure,i);
            return false;
        }
    }
    if (fix->entries) XULU_COUNT("FIX usable %u/%lu\n",usable,(unsigned long)fix->entries);
    uint32_t *buf = malloc(BANK_CHUNK);
    if (!buf) { puts("B7 out of memory"); return false; }
    nrio_cached_logical_page = UINT32_MAX;
    char file[64];
    // A partial scan must neither trust nor publish a full B7 cache.
    const bool splits_only = force == B7_SPLITS;
    bool available = !splits_only;
    const char *root = "fat:/dsystem";
#ifdef XULU_STANDALONE_TWL
    bool mounted = false;
    const bool sdCache = !splits_only && isDSiMode();
    if (sdCache) {
        XULU_STEP("Opening SD cache...");
        const DISC_INTERFACE *sd = get_io_dsisd();
        mounted = sd && fatMountSimple("sd",sd);
        root = "sd:/_xulub7";
        available = mounted && (!mkdir(root,0777) || errno == EEXIST);
        if (!available) XULU_STEP("No SD cache. Full B7 check.");
    }
#else
    const bool sdCache = false;
#endif
    snprintf(file, sizeof(file), "%s/%08lX.B74", root, (unsigned long)key.header);
    const size_t size = sizeof(struct b7_cache) + key.chunks * sizeof(uint32_t);
    struct b7_cache *cache = carry ? *carry : NULL;
    if (carry) *carry = NULL;
    bool rebuild = !splits_only && cache && b7_same_source(&cache->key,&key) &&
                   cache->key.overlay == key.overlay;
    if (!rebuild) { free(cache); cache = splits_only ? NULL : malloc(size); }
    bool imported = false;
    const char *miss = available ? "first run" : "no storage";
    if (rebuild) {
        // No disk cache is published until the physical repairs pass.
        cache->key = key;
        miss = NULL;
        XULU_STEP("Rechecking B7...");
    } else if (!cache) miss = "no memory";
    else if (available) {
        FILE *in = fopen(file, "rb");
        if (in) {
            size_t n = fread(cache, 1, size, in);
            bool exact = n == size && fgetc(in) == EOF && !ferror(in);
            if (fclose(in)) exact = false;
            if (n < 4 || cache->key.magic != B7_MAGIC) can_store = false;
            miss = exact ? b7_miss(cache, &key) : "cache size";
            // nrioTool has no overlay when it verifies a fresh copy.
            // Unobserved chunks are marked for recheck by the producer.
            if (exact && !force && !cache->key.overlay && !key.fix_count) {
                struct b7_key copy_key = key;
                copy_key.overlay = 0;
                if (!b7_miss(cache,&copy_key)) {
                    imported = true;
                    cache->key = key;
                    miss = NULL;
                    XULU_STEP("B7 verified copy");
                }
            }
        } else if (errno != ENOENT) {
            can_store = false;
            miss = "cache open";
        }
    }
    if (force && !rebuild) miss = force==B7_MANUAL ? "manual" : "new FIX";
    unsigned used = 0, moved = 0, total = 0;
    bool ok = true;
    if (splits_only) {
        XULU_STEP("Checking split chunks...");
    } else if (!miss) {
        for (unsigned i = 0; i < key.chunks; ++i) {
            uint32_t prior = cache->tag[i];
            if ((prior & ~1u) != b7_tag(map[i])) ++moved;
            if (prior != b7_tag(map[i])) ++total;
        }
        XULU_COUNT("B7 fast %u/%lu\n", total, (unsigned long)key.chunks);
    } else {
        XULU_COUNT("B7 full: %s\n", miss);
        if (cache) cache->key = key;
    }
    for (unsigned i = 0; ok && i < key.chunks; ++i) {
        uint32_t tag = b7_tag(map[i]);
        bool split = map[i] == UINT32_MAX;
        if (!split && (splits_only || (!miss && cache->tag[i] == tag))) continue;
        if (splits_only && i >= key.bytes / BANK_CHUNK) {
            puts("Incomplete split chunk.");
            ok = false;
            break;
        }
        if (!splits_only && miss && !(i % 128)) {
            // The first progress tick replaces the reason before the next VBlank.
            XULU_COUNT("B7 %s %u/%lu\n", force==B7_MANUAL ? "manual" : "check",
                       i, (unsigned long)key.chunks);
            fflush(stdout);
        }
        unsigned sector = 0, before = used;
        enum b7_result result;
        if (split) {
            if (!plan || !read_checked_chunk(plan->logical[i],buf)) {
                printf("\nSplit read failed %u\n",i);
                ok=false;
                break;
            }
            result = b7_match_copy(map+i,copies,usable,&used,buf,read_slot_page,nrio_check_sector);
        } else {
            result = b7_repair_chunk(map+i,copies,usable,&used,buf,
                                     read_slot_page,nrio_check_sector,&sector);
        }
        if ((result == B7_NO_MATCH || result == B7_COPY_ECC) && plan) {
            if (b7_append(plan,i,buf,false,read_checked_chunk)) {
                if (cache) cache->tag[i] = tag | 1u;
                continue;
            }
            puts("Repair limit or read error");
        }
        if (result == B7_OK) XULU_PROGRESS();
        if (result != B7_OK) {
            const char *reason[] = {"OK", "ROM read", "ROM ECC", "No ECC majority",
                                    "FIX read", "No matching FIX", "FIX ECC"};
            printf("\n%s\nChunk %u sector %u\nNAND %08lX\n", reason[result], i,
                   sector, (unsigned long)map[i]);
            ok = false;
        } else if (cache) {
            // Keep previously weak indices under observation even after a clean read.
            bool watch = before != used || (!miss && !imported && (cache->tag[i] & 1u));
            cache->tag[i] = tag | (unsigned)watch;
        }
    }
    free(buf);
    if (ok && (!plan || !plan->count) && cache && (miss || moved || imported || rebuild) && available && can_store) {
        XULU_STEP("Saving B7 cache...");
        cache->checksum = b7_checksum(cache,key.chunks);
        // DS writes go through a separate FAT driver. Even a failed write
        // can move NAND pages. Reopen the linked driver and rebuild the map.
        if (!sdCache) *refresh = true;
        FILE *out = fopen(file, "wb");
        bool saved = out && fwrite(cache, 1, size, out) == size;
        if (out && fclose(out)) saved = false;
        if (!saved) puts("Cache write failed");
    }
#ifdef XULU_STANDALONE_TWL
    if (mounted) fatUnmount("sd:");
#endif
    if (ok && plan && plan->count && carry) *carry = cache;
    else free(cache);
    return ok;
}
