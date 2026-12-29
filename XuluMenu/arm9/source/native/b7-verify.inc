enum b7_scan { B7_AUTO, B7_MANUAL, B7_AFTER_FIX, B7_SPLITS, B7_QUICK };

static inline enum b7_scan b7_scan_mode(bool banked, bool enabled, bool manual,
                                       bool second, bool created)
{
    if (!banked) return B7_SPLITS;
    if (!enabled && !manual) return B7_QUICK;
    if (second) return B7_AUTO;
    if (manual) return B7_MANUAL;
    return created ? B7_AFTER_FIX : B7_AUTO;
}

// A pending write can leave one complete, clean physical copy even
// when the two backing blocks disagree. Only try the two aligned runs
// supplying this logical chunk. Never flush or release a live FTL block.
static enum b7_result b7_try_runs(uint32_t *address, uint32_t lba, uint32_t *buf,
                                  xulu_physical_sector physical)
{
    if (!physical) return B7_NO_MATCH;
    uint32_t runs[2];
    unsigned count=0;
    for (unsigned i=0; i<BANK_CHUNK/512; ++i) {
        uint32_t at, offset=i*512;
        if (!physical(NULL,lba+i,&at)) return B7_SOURCE_IO;
        if (at<=offset || (at-offset)%BANK_CHUNK) return B7_NO_MATCH;
        if (count && runs[count-1]==at-offset) continue;
        if (count==2 || offset%2048) return B7_NO_MATCH;
        runs[count++]=at-offset;
    }
    if (count!=2) return B7_NO_MATCH;
    unsigned used=0;
    uint32_t candidate;
    enum b7_result result=b7_match_copy(&candidate,runs,count,&used,buf,
                                        read_slot_page,nrio_check_sector);
    if (result!=B7_OK) return result;
    // Re-read through the logical driver after touching the raw page cache.
    // Compare the entire physical copy again before publishing the address.
    uint32_t *again=malloc(BANK_CHUNK);
    if (!again) return B7_NO_MATCH;
    bool stable=read_checked_chunk(lba,again,BANK_CHUNK) && !memcmp(buf,again,BANK_CHUNK);
    free(again);
    if (!stable) return B7_SOURCE_IO;
    result=b7_match_copy(address,&candidate,1,&used,buf,read_slot_page,nrio_check_sector);
    return result==B7_OK ? B7_OK : B7_SOURCE_IO;
}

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
            puts("Cannot read repair data.");
            if (XULU_VERBOSE) printf("FIX map error %u at %u\n", (unsigned)part.failure,i);
            return false;
        }
    }
    if (fix->entries && XULU_VERBOSE) XULU_COUNT("FIX usable %u/%lu\n",usable,(unsigned long)fix->entries);
    uint32_t *buf = malloc(BANK_CHUNK);
    if (!buf) { puts("Not enough memory to check ROM."); return false; }
    nrio_cached_logical_page = UINT32_MAX;
    char file[64];
    // Quick launches can use verified records to locate weak chunks, never
    // to skip a split or certify unscanned data. Leave the on-cart cache alone.
    const bool quick = force == B7_QUICK;
    if (quick) can_store = false;
    const bool splits_only = force == B7_SPLITS;
    // Both launch modes use the already mounted N-Card. Never start
    // the console SD driver while preparing a Slot-1 map.
    const bool available = !splits_only;
    snprintf(file, sizeof(file), "fat:/dsystem/%08lX.B74", (unsigned long)key.header);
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
        XULU_STEP("Rechecking game data...");
    } else if (!cache) miss = "no memory";
    else if (available) {
        XULU_STEP("Checking N-Card cache...");
        FILE *in = fopen(file, "rb");
        if (in) {
            size_t n = fread(cache, 1, size, in);
            bool exact = n == size && fgetc(in) == EOF && !ferror(in);
            if (fclose(in)) exact = false;
            if (n < sizeof(struct b7_key) || cache->key.magic != B7_MAGIC ||
                cache->key.header != key.header) can_store = false;
            miss = exact ? b7_miss(cache, &key) : "cache size";
            // nrioTool has no overlay when it verifies a fresh copy.
            // Unobserved chunks are marked for recheck by the producer.
            if (exact && (!force || quick) && !cache->key.overlay && !key.fix_count) {
                struct b7_key copy_key = key;
                copy_key.overlay = 0;
                if (!b7_miss(cache,&copy_key)) {
                    imported = true;
                    cache->key = key;
                    miss = NULL;
                    XULU_STEP("Copy verified.");
                }
            }
        } else if (errno != ENOENT) {
            can_store = false;
            miss = "cache open";
        }
    }
    if (force && !quick && !rebuild) miss = force==B7_MANUAL ? "manual" : "new FIX";
    unsigned used = 0, moved = 0, total = 0;
    bool ok = true;
    if (quick) {
        if (miss) { free(cache); cache=NULL; }
        XULU_STEP("Checking map repairs...");
    } else if (splits_only) {
        XULU_STEP("Checking split chunks...");
    } else if (!miss) {
        for (unsigned i = 0; i < key.chunks; ++i) {
            uint32_t prior = cache->tag[i];
            if ((prior & ~1u) != b7_tag(map[i])) ++moved;
            if (prior != b7_tag(map[i])) ++total;
        }
        if (XULU_VERBOSE) XULU_COUNT("B7 fast %u/%lu\n", total, (unsigned long)key.chunks);
    } else {
        if (XULU_VERBOSE) XULU_COUNT("B7 full: %s\n", miss);
        if (cache) cache->key = key;
    }
    for (unsigned i = 0; ok && i < key.chunks; ++i) {
        uint32_t tag = b7_tag(map[i]);
        bool split = map[i] == UINT32_MAX;
        if (!split && quick) {
            // Copy hints use 1 for unseen data. A real repair tag also
            // carries a nonzero physical address fingerprint.
            if (!cache || !(cache->tag[i] & 1u) || cache->tag[i]==1u) continue;
        } else if (!split && (splits_only || (!miss && cache->tag[i] == tag))) continue;
        const unsigned offset=i*BANK_CHUNK;
        unsigned remaining=BANK_CHUNK;
        if (split) {
            if (offset>=key.bytes) { ok=false; break; }
            if (key.bytes-offset<BANK_CHUNK) remaining=key.bytes-offset;
        }
        if (!quick && !splits_only && miss && !(i % 128)) {
            // The first progress tick replaces the reason before the next VBlank.
            if (XULU_VERBOSE) XULU_COUNT("B7 %s %u/%lu\n", force==B7_MANUAL ? "manual" : "check",
                       i, (unsigned long)key.chunks);
            else XULU_COUNT("Checking game %lu%%\n",(unsigned long)i*100/key.chunks);
            fflush(stdout);
        }
        unsigned sector = 0, before = used;
        enum b7_result result;
        if (split) {
            if (!plan || !read_checked_chunk(plan->logical[i],buf,remaining)) {
                puts("Cannot read game data.");
                if (XULU_VERBOSE) printf("Split read failed %u\n",i);
                ok=false;
                break;
            }
            result = b7_match_copy(map+i,copies,usable,&used,buf,read_slot_page,nrio_check_sector);
            if (remaining >= BANK_CHUNK && (result==B7_NO_MATCH || result==B7_COPY_ECC))
                result=b7_try_runs(map+i,plan->logical[i],buf,physical_sector);
        } else {
            result = b7_repair_chunk(map+i,copies,usable,&used,buf,
                                     read_slot_page,nrio_check_sector,&sector);
        }
        if ((result == B7_NO_MATCH || result == B7_COPY_ECC) && plan) {
            if (b7_append(plan,i,buf,remaining,read_checked_chunk)) {
                if (cache) cache->tag[i] = tag | 1u;
                continue;
            }
            puts("Could not build a repair.");
        }
        if (result == B7_OK) XULU_PROGRESS();
        if (result != B7_OK) {
            const char *reason[] = {"OK", "ROM read", "ROM ECC", "No ECC majority",
                                    "FIX read", "No matching FIX", "FIX ECC"};
            if (!XULU_VERBOSE) {
                puts(result == B7_COPY_IO ? "Cannot read a repair file." :
                     result == B7_SOURCE_IO ? "Game data could not be read." :
                     "Game data did not verify.");
                puts("Open nrioTool > Check Cart.\nPress Y to scan the cart.");
            } else printf("\n%s\nChunk %u sector %u\nNAND %08lX\n", reason[result], i,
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
        XULU_STEP("Saving verification...");
        cache->checksum = b7_checksum(cache,key.chunks);
        // Even a failed cart write can move physical pages. Rebuild
        // once with cache publication disabled before using the map.
        *refresh = true;
#ifdef XULU_STANDALONE_TWL
        const bool previous = xulu_browser_writes(true);
#endif
        FILE *out = fopen(file, "wb");
        bool saved = out && fwrite(cache, 1, size, out) == size;
        if (out && fclose(out)) saved = false;
#ifdef XULU_STANDALONE_TWL
        xulu_browser_writes(previous);
#endif
        if (!saved) puts("Cache write failed");
    }
    if (ok && plan && plan->count && carry) *carry = cache;
    else free(cache);
    return ok;
}
