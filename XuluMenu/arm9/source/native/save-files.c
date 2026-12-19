#include "save-files.h"
#include "banked.h"
#include "city-integrity.h"
#include "save-record.h"
#include "save-session.h"

#include <errno.h>
#include <stdio.h>
#include "compact-stdio.h"
#include "launch-status.h"
#include <stdlib.h>
#include <string.h>
#ifdef XULU_MENU
#include <nds.h>
#endif
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static const char journal[] = "fat:/dsystem/lastsave.sdb";

struct save_context {
    const struct xulu_sram_bus *bus;
    char path[XULU_SAVE_PATH_BYTES];
    const char *seed;
};

static bool regular_or_missing(const char *path, bool *exists)
{
    struct stat st;
    if (stat(path, &st)) {
        *exists = false;
        return errno == ENOENT;
    }
    *exists = true;
    return S_ISREG(st.st_mode);
}

/* Only the prefix belongs to SRAM. Stream any extension bytes from the
   old save into the staged file, or compare them during verification. */
static bool save_tail(const char *path, size_t offset, FILE *peer, bool compare)
{
    if (!path) return !compare || (fgetc(peer) == EOF && !ferror(peer));
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    // libfat may reject seeking past EOF on a read-only handle.
    bool ok = fseek(file, 0, SEEK_END) == 0;
    long size = ok ? ftell(file) : -1;
    ok = size >= 0;
    if (ok && (size_t)size > offset) {
        ok = fseek(file, (long)offset, SEEK_SET) == 0;
        uint8_t original[512], check[512];
        size_t n;
        while (ok && (n = fread(original, 1, sizeof(original), file)) != 0) {
            if (compare)
                ok = fread(check, 1, n, peer) == n && !memcmp(original, check, n);
            else
                ok = fwrite(original, 1, n, peer) == n;
        }
        ok = ok && !ferror(file);
    }
    if (compare) ok = ok && fgetc(peer) == EOF && !ferror(peer);
    return fclose(file) == 0 && ok;
}

static bool matches_file(const char *path, const uint8_t *data, size_t size, const char *tail)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    uint8_t block[512];
    bool ok = true;
    const size_t prefix = size;
    while (size && ok) {
        size_t take = size < sizeof(block) ? size : sizeof(block);
        ok = fread(block, 1, take, file) == take && !memcmp(block, data, take);
        if (ok) XULU_PROGRESS();
        size -= take;
        data += take;
    }
    ok = ok && save_tail(tail, prefix, file, true);
    return fclose(file) == 0 && ok;
}

/* libfat cannot rename over an existing target. Retain the old version
   until the new file has been synced, moved into place, and verified. */
static bool publish_file(const char *path, const uint8_t *data, size_t size, bool keep_tail)
{
    char staged[XULU_SAVE_PATH_BYTES + 24], old[XULU_SAVE_PATH_BYTES + 24];
    if (snprintf(staged, sizeof(staged), "%s.xulu-new", path) >= (int)sizeof(staged) ||
        snprintf(old, sizeof(old), "%s.xulu-old", path) >= (int)sizeof(old)) return false;

    bool present, previous, temporary;
    if (!regular_or_missing(path, &present) || !regular_or_missing(old, &previous) ||
        !regular_or_missing(staged, &temporary)) return false;
    if (previous && !present) {
        if (rename(old, path)) return false;
        present = true;
        previous = false;
    }
    if (previous) {
        if (!matches_file(path, data, size, keep_tail ? old : NULL)) return false;
        return unlink(old) == 0;
    }
    const char *tail = keep_tail && present ? path : NULL;
    if (present && matches_file(path, data, size, tail)) return true;

    FILE *file = fopen(staged, "wb");
    if (!file) return false;
    bool ok = fwrite(data, 1, size, file) == size &&
              save_tail(tail, size, file, false) &&
              fflush(file) == 0 && fsync(fileno(file)) == 0;
    if (fclose(file)) ok = false;
    if (!ok || !matches_file(staged, data, size, tail)) return false;
    if (present && rename(path, old)) return false;
    if (rename(staged, path)) {
        if (present) (void)rename(old, path);
        return false;
    }
    if (!matches_file(path, data, size, tail ? old : NULL)) return false;
    return !present || unlink(old) == 0;
}

// Only create a new sidecar. Leave earlier files and interrupted transactions intact.
bool xulu_create_fix(const char *name, const uint8_t *data, unsigned bytes)
{
    bool found;
    char path[XULU_SAVE_PATH_BYTES+24];
    if (!data || !bytes || bytes%65536 || bytes>1048576 ||
        strlen(name)>=XULU_SAVE_PATH_BYTES || strlen(name)<5 ||
        (strcmp(name+strlen(name)-4,".FIX") && strcmp(name+strlen(name)-4,".FX2"))) return false;
    const char *suffix[] = {"",".xulu-old",".xulu-new"};
    for (unsigned i=0;i<3;i++) {
        snprintf(path,sizeof(path),"%s%s",name,suffix[i]);
        if (!regular_or_missing(path,&found) || found) return false;
    }
    return publish_file(name,data,bytes,false) && matches_file(name,data,bytes,NULL);
}

static bool pending(void *p, bool *exists)
{
    (void)p;
    if (!regular_or_missing(journal, exists)) return false;
    if (!*exists) return true;

    // XMenu marks a completed save with a zero-filled 512-byte
    // lastsave.sdb. It does not always remove the file.
    FILE *file = fopen(journal, "rb");
    if (!file) return false;
    uint8_t data[512];
    size_t size = fread(data, 1, sizeof(data), file);
    bool ok = !ferror(file);
    if (fclose(file)) ok = false;
    if (!ok) return false;
    if (size == 0 || size == sizeof(data)) {
        size_t i = 0;
        while (i < size && data[i] == 0) ++i;
        if (i == size) {
            // Remove only the confirmed empty marker so the next
            // verified journal can use the stock filename directly.
            if (unlink(journal)) return false;
            *exists = false;
        }
    }
    return true;
}

static bool stock_record_path(char path[XULU_SAVE_PATH_BYTES], bool *banked)
{
    *banked=true; // Preserve unreadable records.
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    FILE *file = fopen(journal, "rb");
    if (!file) return false;
    size_t n = fread(record, 1, sizeof(record), file);
    bool ok = !ferror(file) && n>0;
    if (fclose(file)) ok = false;
    return ok && xulu_parse_record(record, n, path, banked);
}

static bool keep_unmatched_save(const struct xulu_sram_bus *bus, uint8_t *first, uint8_t *second)
{
    if (!xulu_sram_read(bus, first) || !xulu_sram_read(bus, second) ||
        memcmp(first, second, XULU_STOCK_SRAM_BYTES)) return false;
    char folder[48], save[64], record[64];
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(folder, sizeof(folder), "fat:/dsystem/xulu-recovery-%03u", i);
        if (mkdir(folder, 0777)) {
            if (errno == EEXIST) continue;
            return false;
        }
        snprintf(save, sizeof(save), "%s/sram.bin", folder);
        snprintf(record, sizeof(record), "%s/lastsave.sdb", folder);
        // Move the complete original record only after the SRAM backup
        // passed readback. Never guess which .SAV would belong to it.
        if (!publish_file(save, first, XULU_STOCK_SRAM_BYTES, false) ||
            rename(journal, record)) return false;
        printf("Previous SRAM backed up.\nDSYSTEM/xulu-recovery-%03u\n", i);
        return true;
    }
    return false;
}

static bool read_save_prefix(const char *path, void *out, size_t bytes)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    memset(out, 0xff, bytes);
    size_t count = fread(out, 1, bytes, file);
    // Only the first window is loaded. The disk copy can have a longer tail.
    bool ok = !ferror(file) && (count == bytes || feof(file));
    return fclose(file) == 0 && ok;
}

static bool blank_image(const uint8_t *data, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        if (data[i] != 0xff) return false;
    return true;
}

static bool recover_previous(const char *target, bool *exists)
{
    if (!regular_or_missing(target, exists)) return false;
    if (*exists) return true;
    char old[XULU_SAVE_PATH_BYTES + 24];
    if (snprintf(old, sizeof(old), "%s.xulu-old", target) >= (int)sizeof(old)) return false;
    if (!regular_or_missing(old, exists)) return false;
    return !*exists || rename(old, target) == 0;
}

static bool load_save(void *p, void *out, size_t bytes)
{
    const struct save_context *c = p;
    if (bytes != XULU_STOCK_SRAM_BYTES) return false;
    char target[XULU_SAVE_PATH_BYTES + 4];
    snprintf(target, sizeof(target), "fat:%s", c->path);
    bool exists;
    if (!recover_previous(target, &exists)) return false;
    memset(out, 0xff, bytes);
    if (exists && !read_save_prefix(target, out, bytes)) return false;
    if (!c->seed) return true;

    // XMenu can accept two identical erased SRAM reads at power-on.
    // Preserve the last populated DSi window before releasing the card.
    char backup[XULU_SAVE_PATH_BYTES + 16];
    snprintf(backup, sizeof(backup), "%s.xulu-bak", target);
    bool backed_up;
    if (!recover_previous(backup, &backed_up)) return false;
    if (blank_image(out, bytes)) {
        if (backed_up) {
            struct stat st;
            if (stat(backup, &st) || st.st_size != XULU_STOCK_SRAM_BYTES ||
                !read_save_prefix(backup, out, bytes) || blank_image(out, bytes)) return false;
        } else if (!exists) {
            // Import the shared save once, after the prior owner's writeback.
            char source[XULU_SAVE_PATH_BYTES + 4];
            snprintf(source, sizeof(source), "fat:%s", c->seed);
            bool shared;
            if (!regular_or_missing(source, &shared)) return false;
            if (!shared) return true;
            if (!read_save_prefix(source, out, bytes)) return false;
        } else return true;
        if (!publish_file(target, out, bytes, true)) return false;
        if (backed_up || blank_image(out, bytes)) return true;
    }
    return publish_file(backup, out, bytes, false);
}

static bool read_sram(void *p, void *buffer, size_t n)
{
    const struct save_context *c = p;
    return n == XULU_STOCK_SRAM_BYTES && xulu_sram_read(c->bus, buffer);
}

static bool write_sram(void *p, const void *buffer, size_t n)
{
    const struct save_context *c = p;
    return n == XULU_STOCK_SRAM_BYTES && xulu_sram_write(c->bus, buffer);
}

#if !defined(XULU_STANDALONE_TWL) || defined(XULU_MENU)
static bool retry_changed(void *p, const void *wanted, const void *actual, size_t n)
{
    const struct save_context *c = p;
    return n == XULU_STOCK_SRAM_BYTES &&
           xulu_sram_retry_changed(c->bus, wanted, actual, NULL);
}

#endif

static bool mark_pending(void *p)
{
    const struct save_context *c = p;
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    size_t n = xulu_stock_save_record(c->path, record);
    return n && publish_file(journal, record, n, false);
}

static bool publish_save(void *p, const void *data, size_t bytes)
{
    const struct save_context *c = p;
    char target[XULU_SAVE_PATH_BYTES + 4];
    snprintf(target, sizeof(target), "fat:%s", c->path);
    // Do not replace an existing disk save with an erased SRAM image
    // after a dead battery or a loss of power to the save chip.
    if (blank_image(data, bytes)) {
        bool exists;
        if (!regular_or_missing(target, &exists)) return false;
        if (exists) return true;
    }
    return publish_file(target, data, bytes, true);
}

static bool clear_pending(void *p)
{
    (void)p;
    return unlink(journal) == 0;
}

// The stock pair belongs to the cart. SYSTEM.SDB is executable launch
// metadata and may be stale or absent after a patch miss.
static bool open_banks(struct bank_device *d, struct bank_pair *pair)
{
    if (!bank_open(d) || !bank_lookup(d,pair)) {
        puts("Need stock 4 Mbit bank pair.");
        return false;
    }
    return true;
}

static bool verified_overlay(const struct bank_pair *pair)
{
    FILE *f=fopen(BANK_OVERLAY,"rb");
    uint32_t head[4];
    if (!f) { puts("Missing stock SYSTEM.SDB."); return false; }
    bool ok=!fseek(f,0,SEEK_END) && ftell(f)==BANK_BYTES && !fseek(f,0x200,SEEK_SET)
          && fread(head,1,sizeof(head),f)==sizeof(head) && head[0]==0xe012e00e
          && head[1]==pair->addr[0] && head[2]==pair->addr[1] && head[3]==pair->pages;
    if (fclose(f) || !ok || !bank_verify_worker()) { puts("Check stock SYSTEM.SDB."); return false; }
    return true;
}

static bool bank_snapshot(const struct bank_device *d, const struct bank_pair *pair,
                          const struct xulu_sram_bus *bus, uint8_t *out, int *active)
{
    *active=-1;
    for (unsigned i=0;i<2;i++) {
        enum bank_state state=bank_read(d,pair,i,out+i*BANK_BYTES);
        if (state==BANK_INVALID) return false;
        if (state==BANK_ERASED) {
            if (*active>=0) return false;
            *active=(int)i;
        }
    }
    if (*active<0) return true;
    uint8_t *window=out+*active*BANK_BYTES;
    return xulu_sram_select_standard_eeprom(bus) && xulu_sram_read(bus,window) &&
           !blank_image(window,BANK_BYTES);
}


static bool finish_banked(struct save_context *c)
{
    XULU_STEP("Saving both banks...");
    struct bank_device d;
    struct bank_pair pair;
    if (!open_banks(&d,&pair)) return false;
    char path[XULU_SAVE_PATH_BYTES+4], backup[XULU_SAVE_PATH_BYTES+24];
    snprintf(path,sizeof(path),"fat:%s",c->path);
    snprintf(backup,sizeof(backup),"%s.xulu-4m-bak",path);
    uint8_t *data=malloc(BANK_SAVE_BYTES), *check=malloc(BANK_SAVE_BYTES);
    int active,repeat;
    bool ok=data && check && bank_snapshot(&d,&pair,c->bus,data,&active) &&
        bank_snapshot(&d,&pair,c->bus,check,&repeat) && active==repeat &&
        !memcmp(data,check,BANK_SAVE_BYTES);
    // An erased half implies a worker switched banks. Only trust SRAM
    // when the worker also agrees with the registered physical pair.
    if (ok && active>=0) ok=verified_overlay(&pair);
    if (!ok) { puts("Cannot verify both save banks."); goto done; }
    // Limit this experimental guard to the paired test file. A stable
    // but corrupt snapshot must not replace a good save or its backup.
    const bool city = !strcasecmp(c->path, "/BANKTEST/BYC2P.SAV");
    if (city && !blank_image(data, BANK_SAVE_BYTES) && !city_valid(data)) {
        puts("City checksum failed.\nDisk and journal kept.");
        ok=false;
        goto done;
    }
    bool present;
    ok=recover_previous(path,&present);
    if (ok && present) {
        struct stat st;
        ok=!stat(path,&st) && st.st_size==BANK_SAVE_BYTES &&
            read_save_prefix(path,check,BANK_SAVE_BYTES) &&
            matches_file(path,check,BANK_SAVE_BYTES,NULL);
        if (ok && memcmp(check,data,BANK_SAVE_BYTES)) {
            // The stock record must stay live until both the backup and
            // the replacement are verified. Do not publish an erased half
            // over an existing populated one.
            for (unsigned i=0;i<2;i++)
                if (blank_image(data+i*BANK_BYTES,BANK_BYTES) &&
                    !blank_image(check+i*BANK_BYTES,BANK_BYTES)) ok=false;
            if (ok) ok=publish_file(backup,check,BANK_SAVE_BYTES,false);
        }
    }
    if (ok) ok=publish_file(path,data,BANK_SAVE_BYTES,false) &&
               matches_file(path,data,BANK_SAVE_BYTES,NULL) && clear_pending(c);
done:
    free(check);
    free(data);
    return ok;
}

#ifndef XULU_BRIDGE
static bool read_bank_image(const char *rom, uint8_t *image)
{
    FILE *f=fopen(rom,"rb");
    bool ok=f && fread(image,1,BANK_CHUNK,f)==BANK_CHUNK;
    uint32_t offset=0;
    if (ok) {
        memcpy(&offset,image+0x30,4);
        offset&=~(BANK_CHUNK-1u);
        ok=offset>=BANK_CHUNK && offset<=0x10000000u-(BANK_BYTES-BANK_CHUNK) &&
           !fseek(f,offset,SEEK_SET) &&
           fread(image+BANK_CHUNK,1,BANK_BYTES-BANK_CHUNK,f)==BANK_BYTES-BANK_CHUNK;
    }
    if (f && fclose(f)) ok=false;
    return ok;
}

#ifdef XULU_BANK_CHECK
#include "save-type.h"
// Standalone checker never launches the selected ROM or commits a journal.
void xulu_bank_check(const char *rom)
{
    puts("4 Mbit check / read only");
    uint8_t *image=malloc(BANK_BYTES);
    if (!image) { puts("Out of memory."); return; }
    if (!read_bank_image(rom,image)) {
        puts("Cannot read ARM7 window.");
        free(image);
        return;
    }
    unsigned sel=xulu_save_type(image+12);
    printf("Title %.4s  Selector %u\n",(const char*)image+12,sel);
    printf("Unit %02X  ARM7 %08lX\n",image[18],(unsigned long)((uint32_t *)image)[14]);
    struct bank_device d;
    struct bank_pair pair;
    bool geometry=bank_open(&d);
    bool have=geometry && bank_lookup(&d,&pair);
    if (have) {
        printf("Banks %06lX %06lX\n",(unsigned long)pair.addr[0],(unsigned long)pair.addr[1]);
        bool meta=verified_overlay(&pair);
        printf("Stock overlay %s\n",meta?"matches":"unverified");
    } else {
        puts("No verified bank pair.");
        // Placeholders for a RAM-only pattern check. Never pass to NAND.
        pair=(struct bank_pair){{0,0},0};
    }
    bool patch=bank_patch(image,&pair);
    printf("ARM7 match %s\n",patch?"yes":"no");
    if (have) for (unsigned i=0;i<2;i++) {
        enum bank_state state=bank_read(&d,&pair,i,image);
        printf("Bank %u %s\n",i,state==BANK_ERASED?"erased":state==BANK_DATA?"data + ECC OK":"unverified");
    }
    bool exists=false,banked=false;
    char name[XULU_SAVE_PATH_BYTES];
    if (!regular_or_missing(journal,&exists)) puts("Journal read error");
    else if (!exists) puts("No pending record");
    else if (stock_record_path(name,&banked))
        puts(banked?"Pending 4 Mbit save":"Pending ordinary save");
    else puts("Empty or unknown record");
    free(image);
}
#endif

static bool begin_banked(const char *rom, unsigned *overlay)
{
    XULU_STEP("Preparing 4 Mbit save...");
    char name[XULU_SAVE_PATH_BYTES], path[XULU_SAVE_PATH_BYTES+4];
    if (!xulu_stock_save_path(rom,name)) return false;
    uint8_t *image=malloc(BANK_BYTES);
    if (!image) return false;
    bool ok=read_bank_image(rom,image);
    struct bank_device d;
    struct bank_pair pair;
    if (ok) XULU_STEP("Checking ARM7 patch...");
    enum bank_patch_result patch=ok && open_banks(&d,&pair)
        ? bank_try_patch(image,&pair) : BANK_PATCH_ERROR;
    ok=patch!=BANK_PATCH_ERROR;
    if (patch==BANK_PATCH_READY) {
        bool present;
        ok=regular_or_missing(BANK_OVERLAY,&present) && (!present || verified_overlay(&pair));
    }
    if (!ok) { free(image); puts("4 Mbit patch unavailable."); return false; }
    snprintf(path,sizeof(path),"fat:%s",name);
    bool present;
    struct stat st;
    uint8_t *save=malloc(BANK_SAVE_BYTES), *check=malloc(BANK_SAVE_BYTES);
    XULU_STEP("Reading 4 Mbit save...");
    ok=save && check && recover_previous(path,&present);
    if (ok && present) {
        ok=!stat(path,&st) && st.st_size==BANK_SAVE_BYTES &&
           read_save_prefix(path,save,BANK_SAVE_BYTES) && matches_file(path,save,BANK_SAVE_BYTES,NULL);
        if (!ok) puts("Need a 512 KiB save.");
    } else if (ok) memset(save,0xff,BANK_SAVE_BYTES);
    if (ok && present && !strcasecmp(name, "/BANKTEST/BYC2P.SAV") &&
        !memcmp(image+12, "YC2P", 4) && !blank_image(save, BANK_SAVE_BYTES) &&
        !city_valid(save)) {
        puts("City checksum failed.\nLaunch stopped.");
        ok=false;
    }
    // Do not replace the old overlay until the backing data also checks out.
    if (ok) {
        enum bank_state a=bank_read(&d,&pair,0,check);
        enum bank_state b=bank_read(&d,&pair,1,check+BANK_BYTES);
        ok=a!=BANK_INVALID && b!=BANK_INVALID && (a==BANK_DATA || b==BANK_DATA);
    }
    // Reuse the verification buffer to compare the original ROM window.
    // Unmodified chunks stay on the ROM's own physical mapping.
    unsigned mask = 0;
    if (ok && patch == BANK_PATCH_READY) {
        ok = read_bank_image(rom, check);
        for (unsigned i = 0; ok && i < 16; ++i)
            if (memcmp(image + i*BANK_CHUNK, check + i*BANK_CHUNK, BANK_CHUNK))
                mask |= 1u << i;
        if (!(mask & 1)) ok = false;
    }
    if (ok && patch==BANK_PATCH_READY) ok=publish_file(BANK_OVERLAY,image,BANK_BYTES,false) &&
               matches_file(BANK_OVERLAY,image,BANK_BYTES,NULL);
    free(image);
    // All file writes have finished. Revalidate the live geometry and
    // both persisted addresses before allowing a raw bank restore.
    struct bank_pair confirmed;
    if (ok) ok=open_banks(&d,&confirmed) && !memcmp(&pair,&confirmed,sizeof(pair)) &&
               (patch!=BANK_PATCH_READY || verified_overlay(&confirmed));
    if (ok) {
        XULU_STEP("Restoring both banks...");
        ok=bank_restore(&d,&pair,save,check);
    }
    free(check);
    free(save);
    if (!ok) { puts("4 Mbit setup failed."); return false; }
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    const size_t size=xulu_bank_record(name,record);
    if (!size || !publish_file(journal,record,size,false)) return false;
    *overlay=mask;
    if (!*overlay) puts("No ARM7 save patch.\nProgress may be lost.");
    return true;
}

#endif

bool xulu_stage_native_save(const char *rom, const struct xulu_sram_bus *bus, unsigned selector)
{
    return xulu_stage_game_save(rom, bus, selector, false);
}

bool xulu_stage_game_save(const char *rom, const struct xulu_sram_bus *bus,
                          unsigned selector, bool enhanced)
{
    unsigned overlay;
    return xulu_stage_launch_save(rom,bus,selector,enhanced,&overlay);
}

bool xulu_stage_launch_save(const char *rom, const struct xulu_sram_bus *bus,
                            unsigned selector, bool enhanced, unsigned *overlay)
{
    XULU_STEP("Checking save files...");
    *overlay=0;
    const bool standard = selector != 0 && selector != 4;
    char selected[XULU_SAVE_PATH_BYTES];
    if (standard && !xulu_stock_save_path(rom, selected)) {
        puts("Invalid game save path.");
        return false;
    }
    struct save_context c = {.bus = bus};
    char original[XULU_SAVE_PATH_BYTES];
    if (standard && enhanced) {
        const size_t length = strlen(selected);
        if (length + 4 >= sizeof(selected)) {
            puts("DSi save path too long.");
            return false;
        }
        strcpy(original, selected);
        strcpy(selected + length - 4, ".dsi.SAV");
        c.seed = original;
    }
    bool exists;
    if (!pending(&c, &exists)) return false;
    if (!exists && selector == 0) return true;
    bool banked=false;
    const bool unmatched = exists && !stock_record_path(c.path,&banked);
    if (banked) {
        if (unmatched || !finish_banked(&c)) {
            puts("4 Mbit save still pending.");
            return false;
        }
        exists=false;
        if (!selector) return true;
    }
    if (selector==4) {
#ifdef XULU_BRIDGE
        return false; // The bridge can finish saves but never stages a game.
#else
        if (enhanced) {
            puts("4 Mbit patch needs DS mode.");
            return false;
        }
        if (exists && !xulu_stage_native_save(NULL,bus,0)) return false;
        return begin_banked(rom,overlay);
#endif
    }
    if (mkdir("fat:/dsystem", 0777) && errno != EEXIST) return false;
    uint8_t *first = malloc(XULU_STOCK_SRAM_BYTES), *second = malloc(XULU_STOCK_SRAM_BYTES);
    if (!first || !second) {
        free(first);
        free(second);
        puts("Not enough memory for save.");
        return false;
    }
    enum xulu_save_result result;
    const char *phase = "save writeback";
    // Stock uDisk selects the ordinary menu save mode before XMenu
    // touches SRAM, including its snapshot of the previous title.
    // Keep that mode across readback and retries. The retail loader
    // selects the actual game's mode later, before entering the game.
    const bool uses_sram = exists || standard;
    if (uses_sram && !xulu_sram_select_standard_eeprom(bus)) {
        puts("Could not initialize menu save mode.");
        free(first);
        free(second);
        return false;
    }
    const struct xulu_save_io io = {
        &c, pending, load_save, write_sram, read_sram, mark_pending,
        publish_save, clear_pending,
#ifdef XULU_MENU
        isDSiMode() ? NULL : retry_changed
#elif defined(XULU_STANDALONE_TWL)
        NULL  // XMenu retries the full 256 KiB on each mismatch.
#else
        retry_changed
#endif
    };
    // Stock keeps the pending record and does not upload SRAM again
    // on a same-title launch. Check for a stable non-erased image so
    // a lost SRAM window can still try restoring the disk save.
    if (exists && !unmatched && standard && !strcasecmp(c.path, selected) &&
        xulu_sram_read(bus, first) && xulu_sram_read(bus, second) &&
        !memcmp(first, second, XULU_STOCK_SRAM_BYTES)) {
        size_t i = 0;
        while (i < XULU_STOCK_SRAM_BYTES && first[i] == 0xff) ++i;
        if (i != XULU_STOCK_SRAM_BYTES) {
            free(first);
            free(second);
            return true;
        }
    }
    if (unmatched) {
        phase = "SRAM recovery backup";
        result = keep_unmatched_save(bus, first, second)
                 ? XULU_SAVE_OK : XULU_SAVE_COMMIT_FAILED;
    } else {
        if (exists) XULU_STEP("Writing previous save...");
        result = exists ? xulu_save_finish(&io, first, second, XULU_STOCK_SRAM_BYTES)
                        : XULU_SAVE_OK;
    }
    if (result == XULU_SAVE_OK && standard) {
        strcpy(c.path, selected);
        XULU_STEP("Restoring save...");
        phase = "save restore";
        result = xulu_save_begin(&io, first, second, XULU_STOCK_SRAM_BYTES);
    }
    if (result == XULU_SAVE_VERIFY_FAILED) {
        printf("Could not verify %s.\n", phase);
        size_t blank = 0;
        while (blank < XULU_STOCK_SRAM_BYTES && second[blank] == 0xff) ++blank;
        if (blank == XULU_STOCK_SRAM_BYTES) puts("Entire readback is FF.");
        for (unsigned i = 0; i < XULU_STOCK_SRAM_BYTES; ++i) {
            if (first[i] == second[i]) continue;
            printf("+%05X  %02X / %02X\n", i, first[i], second[i]);
            break;
        }
    }
    else if (result == XULU_SAVE_READBACK_FAILED) puts("SRAM readback failed.");
    else if (result != XULU_SAVE_OK) printf("Could not complete %s.\n", phase);
    free(first);
    free(second);
    return result == XULU_SAVE_OK;
}
