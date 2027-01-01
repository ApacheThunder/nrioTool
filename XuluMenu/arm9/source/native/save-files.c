#include "save-files.h"
#include "banked.h"
#include "city-integrity.h"
#include "diamond-integrity.h"
#ifdef XULU_IRAI_PREVIEW
#include "bw-integrity.h"
#endif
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

// nrioTool mounts the same cart under cart: while SD stays accessible.
#ifndef XULU_SAVE_DEVICE
#define XULU_SAVE_DEVICE "fat:"
#endif
#define JOURNAL_PATH XULU_SAVE_DEVICE "/dsystem/lastsave.sdb"
static const char journal[] = JOURNAL_PATH;

// Bound afresh for each retail launch, after conflict resolution. Pending
// writes always use the on-cart record, even after a mode or settings change.
static bool shared_save;
void xulu_set_shared_save(bool enabled) { shared_save=enabled; }


// Stock can leave padding beyond the three record copies. Bind the
// transaction to the file length and all bytes the decoder can consume.
struct journal_snapshot {
    off_t size;
    uint8_t bytes[XULU_SAVE_RECORD_BYTES];
};

struct save_context {
    struct journal_snapshot owner;
    bool bound;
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

#ifdef XULU_MENU
bool xulu_store_ar(const char *path, const uint8_t *data, unsigned bytes)
{
    return publish_file(path,data,bytes,false) && matches_file(path,data,bytes,NULL);
}
#endif

// Only create a new sidecar. Leave earlier files and interrupted transactions intact.
bool xulu_create_fix(const char *name, const uint8_t *data, unsigned bytes)
{
    bool found;
    char path[XULU_SAVE_PATH_BYTES+24];
#ifndef XULU_BRIDGE
#ifdef XULU_APFIX
    // Generated caches use a dedicated content-derived name. Never replace
    // a differing file, even on a name collision or a failed prior copy.
    if (!strncmp(name,"fat:/DSYSTEM/",13) && strlen(name)==25 &&
        !strcmp(name+21,".XOV") && strspn(name+13,"0123456789ABCDEF")==8) {
        if (!data || bytes<2*BANK_CHUNK || bytes%BANK_CHUNK || memcmp(data,"XOV1",4) ||
            !regular_or_missing(name,&found)) return false;
        if (found) return matches_file(name,data,bytes,NULL);
    } else
#endif
    if (!strcmp(name,XULU_PAD_PATH)) {
        if (!data || bytes!=BANK_CHUNK) return false;
        for (unsigned i=0;i<bytes;i++) if (data[i]!=0xff) return false;
    } else
#endif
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

static size_t record_bytes(const struct journal_snapshot *r)
{
    return r->size > (off_t)sizeof(r->bytes) ? sizeof(r->bytes) : (size_t)r->size;
}

static bool read_record(struct journal_snapshot *r)
{
    struct stat st;
    if (stat(journal,&st) || !S_ISREG(st.st_mode) || st.st_size < 0) return false;
    r->size=st.st_size;
    size_t n=record_bytes(r);
    FILE *file=fopen(journal,"rb");
    if (!file) return false;
    bool ok=fread(r->bytes,1,n,file)==n &&
        (r->size>(off_t)n || fgetc(file)==EOF) && !ferror(file);
    return !fclose(file) && ok;
}

static bool same_record(const struct save_context *c)
{
    struct journal_snapshot now;
    return c->bound && read_record(&now) && c->owner.size==now.size &&
           !memcmp(c->owner.bytes,now.bytes,record_bytes(&now));
}

#if defined(XULU_MENU) || defined(XULU_TEST_UNPUBLISHED)
// Only an exact, unpublished ordinary launch record is safe to park.
// Never guess at the owner of an active, torn, or banked transaction.
static bool read_save_prefix(const char *path, void *out, size_t bytes);
static bool park_unpublished(void)
{
    const char *tmp=JOURNAL_PATH ".xulu-new";
    bool found;
    if (!regular_or_missing(tmp,&found)) return false;
    if (!found) return true;
    struct stat st;
    if (stat(tmp,&st) || st.st_size<12 || st.st_size>XULU_SAVE_RECORD_BYTES)
        return false;
    size_t n=st.st_size;
    uint8_t *data=malloc(2*XULU_SAVE_RECORD_BYTES+XULU_SAVE_PATH_BYTES);
    if (!data) return false;
    uint8_t *expected=data+XULU_SAVE_RECORD_BYTES;
    char *name=(char *)(expected+XULU_SAVE_RECORD_BYTES);
    bool ok=read_save_prefix(tmp,data,n) && xulu_stock_save_parse(data,n,name) &&
            xulu_stock_save_record(name,expected)==n && !memcmp(expected,data,n);
    if (ok) {
        ok=false;
        for (unsigned i=0; i<100; ++i) {
            char archive[48];
            snprintf(archive,sizeof archive,XULU_SAVE_DEVICE "/dsystem/UNSENT%02u.SDB",i);
            if (!regular_or_missing(archive,&found)) break;
            if (found) continue;
            ok=regular_or_missing(journal,&found) && !found &&
               regular_or_missing(JOURNAL_PATH ".xulu-old",&found) && !found &&
               matches_file(tmp,data,n,NULL) && !rename(tmp,archive) &&
               matches_file(archive,data,n,NULL);
            break;
        }
    }
    free(data);
    return ok;
}
#endif

static bool pending(void *p, bool *exists)
{
    struct save_context *c=p;
    if (c->bound) {
        *exists=true;
        return same_record(c);
    }
    // No normal launch rotates an active journal. Never supersede a
    // stranded old record, even if the live filename is absent.
    bool old;
    if (!regular_or_missing(JOURNAL_PATH ".xulu-old",&old) || old ||
        !regular_or_missing(journal,exists)) return false;
    if (!*exists) {
#if defined(XULU_MENU) || defined(XULU_TEST_UNPUBLISHED)
        if (!park_unpublished()) {
            puts("Check LASTSAVE.SDB.xulu-new.\nKeep SRAM and save backups.");
            return false;
        }
#endif
        return true;
    }
#ifdef XULU_MENU
    XULU_STEP("Reading save record...");
#endif
    if (!read_record(&c->owner)) return false;
    c->bound=true;
    // Stock completion markers are empty or exactly one zero sector.
    // A partial read or a longer file with a blank prefix is ambiguous.
    size_t n=record_bytes(&c->owner);
    size_t i=0;
    while (i<n && i<512 && !c->owner.bytes[i]) ++i;
    if (i==n || i==512) {
        if ((c->owner.size!=0 && c->owner.size!=512) ||
            !same_record(c)) return false;
        // A completed stock record is idle. Deleting it on first boot can
        // trigger a full FAT block rewrite before the browser ever opens.
        bool staged;
        if (!regular_or_missing(JOURNAL_PATH ".xulu-new",&staged) || staged)
            return false;
        c->bound=false;
        *exists=false;
    }
    return true;
}

static bool release_owner(struct save_context *c, const char *archive)
{
    if (!same_record(c)) return false;
    if (archive ? rename(journal,archive) : unlink(journal)) return false;
    c->bound=false;
    return true;
}

static bool keep_unmatched_save(struct save_context *c, uint8_t *first, uint8_t *second)
{
    const struct xulu_sram_bus *bus=c->bus;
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
            !release_owner(c,record)) return false;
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
    char target[XULU_SAVE_PATH_BYTES + sizeof(XULU_SAVE_DEVICE) - 1];
    snprintf(target, sizeof(target), XULU_SAVE_DEVICE "%s", c->path);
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

// Accept only the two stock completion markers. Recheck immediately
// before a new game takes ownership. Startup and previews never consume one.
static bool journal_available(bool consume)
{
    struct stat st;
    if (stat(journal,&st)) return errno==ENOENT;
    if (!S_ISREG(st.st_mode) || (st.st_size!=0 && st.st_size!=512)) return false;
    static const uint8_t zeros[512]={0};
    if (!matches_file(journal,zeros,st.st_size,NULL)) return false;
    if (!consume) return true;
    return matches_file(journal,zeros,st.st_size,NULL) && !unlink(journal);
}

static bool create_record(const uint8_t *record, size_t bytes)
{
    bool found;
    return bytes && regular_or_missing(JOURNAL_PATH ".xulu-old",&found) && !found &&
           regular_or_missing(JOURNAL_PATH ".xulu-new",&found) && !found &&
           journal_available(true) && regular_or_missing(journal,&found) && !found &&
           publish_file(journal,record,bytes,false);
}

static bool mark_pending(void *p)
{
    const struct save_context *c = p;
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    size_t n = xulu_stock_save_record(c->path, record);
    return create_record(record,n);
}

static bool publish_save(void *p, const void *data, size_t bytes)
{
    XULU_STEP("Writing previous save...");
    const struct save_context *c = p;
    char target[XULU_SAVE_PATH_BYTES + sizeof(XULU_SAVE_DEVICE) - 1];
    snprintf(target, sizeof(target), XULU_SAVE_DEVICE "%s", c->path);
    if (!same_record(c)) return false;
    // Do not replace an existing disk save with an erased SRAM image
    // after a dead battery or a loss of power to the save chip.
    if (blank_image(data, bytes)) {
        bool exists;
        if (!recover_previous(target,&exists)) return false;
        // A blank window cannot validate a partially published replacement.
        char side[XULU_SAVE_PATH_BYTES + 24];
        bool found;
        snprintf(side,sizeof(side),"%s.xulu-old",target);
        if (!regular_or_missing(side,&found) || found) return false;
        snprintf(side,sizeof(side),"%s.xulu-new",target);
        if (!regular_or_missing(side,&found) || found) return false;
        if (exists) {
            struct stat st;
            if (stat(target,&st) || st.st_size<=0) return false;
            FILE *file=fopen(target,"rb");
            if (!file) return false;
            bool ok=save_tail(target,0,file,true);
            return !fclose(file) && ok;
        }
    }
    return publish_file(target, data, bytes, true);
}

static bool clear_pending(void *p)
{
#ifdef XULU_MENU
    XULU_STEP("Closing save record...");
#endif
    return release_owner(p,NULL);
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

#ifndef XULU_BRIDGE
// Only for staging a new launch. A pending save still requires real bank data.
static bool first_bank_launch(void)
{
    if (!journal_available(false)) return false;
    const char *blockers[] = {JOURNAL_PATH ".xulu-old", JOURNAL_PATH ".xulu-new",
                              "fat:/dsystem/BANKNEW.TMP", "fat:/dsystem/X4NEW20.TMP"};
    for (unsigned i=0; i<sizeof(blockers)/sizeof(*blockers); ++i) {
        bool exists;
        if (!regular_or_missing(blockers[i],&exists) || exists) return false;
    }
    return true;
}
#endif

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
        enum bank_state state=bank_read_save(d,pair,i,out+i*BANK_BYTES);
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


enum save_game { SAVE_GENERIC, SAVE_DIAMOND, SAVE_CITY };

static enum save_game game_code(const uint8_t *code)
{
    if (!memcmp(code,"ADAE",4)) return SAVE_DIAMOND;
    if (!memcmp(code,"YC2P",4)) return SAVE_CITY;
    return SAVE_GENERIC;
}

// The stock journal records the save path, not the game code. Read the
// sibling header, including for renamed ROMs. Do not trust a stale overlay.
static bool pending_game(const char *path, enum save_game *game)
{
    char rom[XULU_SAVE_PATH_BYTES+sizeof(XULU_SAVE_DEVICE)-1];
    strcpy(rom,path);
    const char *ext[]={".NDS",".DSI",".APP",".SRL"};
    for (unsigned i=0; i<sizeof(ext)/sizeof(ext[0]); ++i) {
        strcpy(rom+strlen(rom)-4,ext[i]);
        FILE *f=fopen(rom,"rb");
        if (!f) {
            if (errno==ENOENT) continue;
            return false;
        }
        uint8_t header[16];
        bool ok=fread(header,1,sizeof(header),f)==sizeof(header) && !ferror(f);
        if (fclose(f) || !ok) return false;
        *game=game_code(header+12);
        return true;
    }
    // Preserve checks for the original test files even after ROM removal.
    *game=!strcasecmp(path,XULU_SAVE_DEVICE "/BANKTEST/BYC2P.SAV") ? SAVE_CITY :
          !strcasecmp(path,XULU_SAVE_DEVICE "/BANKTEST/BADAE.SAV") ? SAVE_DIAMOND : SAVE_GENERIC;
    return true;
}

static bool check_image(enum save_game game, const uint8_t *data, struct diamond_slot slots[2])
{
    if (game==SAVE_GENERIC || blank_image(data,BANK_SAVE_BYTES)) return true;
    if (game==SAVE_CITY) {
        if (city_valid(data)) return true;
        puts("City checksum failed.");
    } else {
        if (diamond_valid(data,slots)) return true;
        puts("Diamond save check failed.");
    }
    return false;
}

static bool finish_banked(struct save_context *c, const char *reviewed)
{
    XULU_STEP("Saving both banks...");
    struct bank_device d;
    struct bank_pair pair;
    if (!open_banks(&d,&pair)) return false;
    char path[XULU_SAVE_PATH_BYTES+sizeof(XULU_SAVE_DEVICE)-1], backup[XULU_SAVE_PATH_BYTES+24];
    snprintf(path,sizeof(path),XULU_SAVE_DEVICE "%s",c->path);
    snprintf(backup,sizeof(backup),"%s.xulu-4m-bak",path);
    uint8_t *data=malloc(BANK_SAVE_BYTES), *check=malloc(BANK_SAVE_BYTES);
    int active,repeat;
    bool ok=data && check && bank_snapshot(&d,&pair,c->bus,data,&active) &&
        bank_snapshot(&d,&pair,c->bus,check,&repeat) && active==repeat &&
        !memcmp(data,check,BANK_SAVE_BYTES);
    // An erased half implies a worker switched banks. Only trust SRAM
    // when the worker also agrees with the registered physical pair.
    if (ok && active>=0) ok=verified_overlay(&pair);
    if (ok && reviewed) ok=matches_file(reviewed,data,BANK_SAVE_BYTES,NULL);
    if (!ok) { puts("Cannot verify both save banks."); goto done; }
    enum save_game game;
    struct diamond_slot next[2]={0};
    if (!pending_game(path,&game) || !check_image(game,data,next)) {
        puts("Disk and journal kept.");
        ok=false;
        goto done;
    }
    bool present;
    ok=same_record(c);
#ifdef XULU_IRAI_WRITE
    // A banked native save is owned by the sibling .nds image. Bind
    // writeback to the same game and revision as the active overlay.
    size_t len=strlen(path);
    size_t owner_bytes=12+3*(strlen(c->path)+1);
    // A damaged shared owner must not silently become an ordinary DS
    // writeback. The seven-byte trailer never ends on a 512-byte boundary.
    if (!ok || record_bytes(&c->owner)<owner_bytes) { ok=false; goto done; }
    size_t extra=record_bytes(&c->owner)-owner_bytes;
    bool shared=extra==7;
    if ((shared && memcmp(c->owner.bytes+owner_bytes,"TWL",3)) ||
        (!shared && extra &&
         !memcmp(c->owner.bytes+owner_bytes,"TWL",extra<3?extra:3))) {
        puts("Incomplete DSi save owner.");
        ok=false;
        goto done;
    }
    bool trial=shared || (len>8 && !strcasecmp(path+len-8,".dsi.SAV"));
    // A DS game named "game.dsi.nds" can also own "game.dsi.SAV".
    // Keep DS handling only when there is no second possible owner.
    if (trial && !shared) {
        char dsrom[sizeof(path)];
        memcpy(dsrom,path,len-4);
        strcpy(dsrom+len-4,".nds");
        bool ds_exists;
        if (!regular_or_missing(dsrom,&ds_exists)) { ok=false; goto done; }
        if (ds_exists) {
            char sibling[sizeof(path)];
            memcpy(sibling,path,len-8);
            strcpy(sibling+len-8,".nds");
            bool conflict;
            if (!regular_or_missing(sibling,&conflict) || conflict) {
                puts("Ambiguous DSi save owner.");
                ok=false;
                goto done;
            }
            trial=false;
        }
    }
    uint8_t title[32];
    if (trial) {
        char rom[sizeof(path)];
        size_t suffix=shared?4:8;
        memcpy(rom,path,len-suffix);
        strcpy(rom+len-suffix,".nds");
        uint8_t mapped[32];
        ok=ok && read_save_prefix(rom,title,sizeof(title)) &&
           (!shared || !memcmp(title+12,c->owner.bytes+owner_bytes+3,4)) &&
           read_save_prefix(BANK_OVERLAY,mapped,sizeof(mapped)) &&
           !memcmp(title,mapped,sizeof(title)) && (title[18]==2 || title[18]==3) &&
           verified_overlay(&pair) && (!bw_title(title+12) || bw_named_save(data,title+12));
    }
    // Verify the recorded title before recovering or rotating any files.
#endif
    ok=ok && recover_previous(path,&present);
#ifdef XULU_IRAI_WRITE
    if (trial && (!ok || !present)) {
        puts("DSi save incomplete. Kept.");
        ok=false;
        goto done;
    }
#endif
    if (ok && present) {
        struct stat st;
        ok=!stat(path,&st) && st.st_size==BANK_SAVE_BYTES &&
            read_save_prefix(path,check,BANK_SAVE_BYTES) &&
            matches_file(path,check,BANK_SAVE_BYTES,NULL);
        if (ok && memcmp(check,data,BANK_SAVE_BYTES)) {
#ifdef XULU_IRAI_WRITE
            if (trial && bw_title(title+12) && !bw_newer(check,data,title+12)) {
                puts("DSi save conflict. Kept.");
                ok=false;
                goto done;
            }
#endif
            // The stock record must stay live until both the backup and
            // the replacement are verified. Do not publish an erased half
            // over an existing populated one.
            for (unsigned i=0;i<2;i++)
                if (blank_image(data+i*BANK_BYTES,BANK_BYTES) &&
                    !blank_image(check+i*BANK_BYTES,BANK_BYTES)) ok=false;
            // Check the previous image before rotating the backup. A
            // checksum alone does not distinguish old and new captures.
            if (ok && game!=SAVE_GENERIC && !blank_image(check,BANK_SAVE_BYTES)) {
                struct diamond_slot prior[2]={0};
                ok=check_image(game,check,prior);
                if (ok && game==SAVE_DIAMOND && (!next[0].data || !diamond_advances(next,prior))) {
                    puts("Diamond save conflict.\nCheck trainer and counters.");
                    ok=false;
                }
                // Freeplay has no verified monotonic counter. Only flag
                // an exact return to the previous, different disk image.
                if (ok && game==SAVE_CITY && matches_file(backup,data,BANK_SAVE_BYTES,NULL)) {
                    puts("City matches older backup.\nCheck save before retry.");
                    ok=false;
                }
            }
            // If a prior rename left both versions, do not rotate a
            // possibly torn live image over the verified backup.
            char old[XULU_SAVE_PATH_BYTES+24];
            bool prior;
            snprintf(old,sizeof(old),"%s.xulu-old",path);
            if (ok) ok=regular_or_missing(old,&prior) && !prior &&
                       publish_file(backup,check,BANK_SAVE_BYTES,false);
        }
    }
    if (ok) ok=same_record(c) && publish_file(path,data,BANK_SAVE_BYTES,false) &&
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

#ifdef XULU_IRAI_PREVIEW
#include "irai-preview.h"

struct bw_paths {
    char ds[BW_NAME_BYTES], dsi[BW_NAME_BYTES], note[BW_NAME_BYTES];
};

static bool bw_paths_for(struct bw_paths *names, const char *path)
{
    return !strpbrk(path,"/:\\") && bw_save_name(names->ds,path,".SAV") &&
           bw_save_name(names->dsi,path,shared_save?".SAV":".dsi.SAV") &&
           bw_save_name(names->note,path,shared_save?".SAV.xulu-restore":BW_NOTE_SUFFIX);
}

#ifdef XULU_IRAI_WRITE
static bool bw_clean_target(const char *target)
{
    char side[BW_NAME_BYTES+10];
    bool found;
    snprintf(side,sizeof(side),"%s.xulu-old",target);
    if (!regular_or_missing(side,&found) || found) return false;
    snprintf(side,sizeof(side),"%s.xulu-new",target);
    return regular_or_missing(side,&found) && !found;
}

// A new Black/White game needs a named trainer before the DSi worker
// can verify ownership. Never treat a read failure or a torn file as new.
bool bw_needs_first_save(const char *path, const uint8_t *code)
{
    struct bw_paths names;
    bool found;
    if (!bw_title(code) || !bw_paths_for(&names,path) ||
        !bw_clean_target(names.ds) || !bw_clean_target(names.dsi) ||
        !regular_or_missing(names.note,&found) || found ||
        !regular_or_missing(names.ds,&found)) return false;
    if (!found) return true;
    uint8_t *data=malloc(BANK_SAVE_BYTES);
    bool fresh=data && read_save_prefix(names.ds,data,BANK_SAVE_BYTES) &&
               blank_image(data,BANK_SAVE_BYTES) &&
               matches_file(names.ds,data,BANK_SAVE_BYTES,NULL);
    free(data);
    return fresh;
}

static bool irai_manual_restore(const uint8_t *resident, const uint8_t *selected,
                                const char *receipt, const uint8_t *code)
{
    struct irai_restore_note note;
    return read_save_prefix(receipt,(uint8_t *)&note,sizeof(note)) &&
           matches_file(receipt,(const uint8_t *)&note,sizeof(note),NULL) &&
           irai_note_valid(&note,code,shared_save) && note.selected==irai_image_tag(selected) &&
           matches_file(note.archive,resident,BANK_SAVE_BYTES,NULL);
}
#endif

bool irai_preview_storage(const char *path, const struct xulu_sram_bus *bus,
                          uint8_t *image, int *active)
{
    struct bw_paths names;
    if (!bw_paths_for(&names,path)) return false;
    char alias[BW_NAME_BYTES];
    bool conflict;
    if (!bw_save_name(alias,path,".dsi.nds") ||
        !regular_or_missing(alias,&conflict) || conflict) return false;
    const char *save=names.ds;
    struct bank_device d;
    struct bank_pair pair;
    bool present;
    if (!journal_available(false) ||
        !regular_or_missing(JOURNAL_PATH ".xulu-old",&present) || present ||
        !regular_or_missing(JOURNAL_PATH ".xulu-new",&present) || present ||
        !open_banks(&d,&pair) || !read_bank_image(path,image) ||
        (image[18]!=2 && image[18]!=3) || image[0x96] || image[0x97] ||
        bank_try_patch(image,&pair)!=BANK_PATCH_READY) return false;
#ifdef XULU_IRAI_WRITE
    if (!bw_title(image+12)) {
        // Never infer ownership from matching bank contents. Stage first,
        // then restore the exact per-game file, even if another game ran.
        *active=IRAI_RESTORE;
        return true;
    }
#endif
#ifdef XULU_IRAI_WRITE
    // A newly provisioned pair has ECC but no prior SYSTEM.SDB. A live
    // SRAM window, nonblank bank or missing DSi save is not a fresh pair.
    if (!regular_or_missing(BANK_OVERLAY,&present)) return false;
    if (!present) {
        uint8_t *tmp=malloc(BANK_SAVE_BYTES);
        bool ready=tmp && bw_clean_target(BANK_OVERLAY) &&
            read_save_prefix(names.dsi,tmp,BANK_SAVE_BYTES) &&
            matches_file(names.dsi,tmp,BANK_SAVE_BYTES,NULL) && bw_named_save(tmp,image+12);
        for (unsigned i=0;i<2 && ready;i++) {
            ready=bank_read_save(&d,&pair,i,tmp)==BANK_DATA;
            for (unsigned j=0;ready && j<BANK_BYTES;j++) ready=tmp[j]==0xff;
        }
        free(tmp);
        if (!ready) { puts("Check DSi save and banks."); return false; }
        *active=IRAI_RESTORE;
        return true;
    }
#endif
    if (!bw_title(image+12) || !verified_overlay(&pair)) return false;
    // Only the first 16 KiB will be mapped from SYSTEM.SDB.
    FILE *f=fopen(BANK_OVERLAY,"rb");
    if (!f) return false;
    uint8_t *copy=malloc(BANK_SAVE_BYTES);
    bool ok=copy && fread(copy,1,BANK_CHUNK,f)==BANK_CHUNK && !ferror(f);
    if (fclose(f) || !ok) {
        free(copy);
        return false;
    }
    bool same_overlay=!memcmp(copy,image,BANK_CHUNK);
    const char *source=save;
#ifdef XULU_IRAI_WRITE
    if (!regular_or_missing(names.dsi,&present)) ok=false;
    if (ok && (present || !same_overlay)) {
        if (present) source=names.dsi;
        // A different title can own both banks or just the SRAM window.
        // Never restore a missing, damaged or unrelated save.
        uint8_t *saved=malloc(BANK_SAVE_BYTES);
        ok=saved && read_save_prefix(source,saved,BANK_SAVE_BYTES) &&
           matches_file(source,saved,BANK_SAVE_BYTES,NULL) && bw_named_save(saved,image+12);
        if (ok && same_overlay) {
            int resident;
            ok=bank_snapshot(&d,&pair,bus,copy,&resident);
            if (ok && memcmp(saved,copy,BANK_SAVE_BYTES)) {
                // Never discard newer coherent progress from this trainer.
                if (bw_named_save(copy,image+12) && irai_same_trainer(saved,copy) &&
                    bw_count(copy)>=bw_count(saved) &&
                    !matches_file(save,copy,BANK_SAVE_BYTES,NULL) &&
                    !irai_manual_restore(copy,saved,names.note,image+12)) ok=false;
                same_overlay=false;
            }
        }
        free(saved);
        if (ok && !same_overlay) {
            *active=IRAI_RESTORE;
            free(copy);
            return true;
        }
    }
#endif
    if (!same_overlay) ok=false;
    int first=-1;
    for (int i=0;i<2 && ok;i++) {
        ok=bank_snapshot(&d,&pair,bus,copy,active) &&
           matches_file(source,copy,BANK_SAVE_BYTES,NULL) && bw_named_save(copy,image+12);
        if (!i) first=*active;
        else if (first!=*active) ok=false;
    }
    free(copy);
    if (!ok) puts("Check game save and banks.");
    return ok;
}

#ifdef XULU_IRAI_WRITE
// Reuse the ordinary bank restore checks after the selected ARM7 image
// has passed staging. A failed restore never publishes a new journal.
bool irai_restore_banks(const uint8_t *image, const char *path)
{
    struct bw_paths names;
    if (!bw_paths_for(&names,path)) return false;
    struct bank_device d;
    struct bank_pair pair,confirmed;
    bool found;
    if (!image || !journal_available(false) ||
        !regular_or_missing(JOURNAL_PATH ".xulu-old",&found) || found ||
        !regular_or_missing(JOURNAL_PATH ".xulu-new",&found) || found ||
        !bw_clean_target(names.dsi) || !bw_clean_target(BANK_OVERLAY) ||
        !open_banks(&d,&pair) || !regular_or_missing(BANK_OVERLAY,&found) ||
        (found && !verified_overlay(&pair)) ||
        xulu_twl_word(image+0x204)!=pair.addr[0] ||
        xulu_twl_word(image+0x208)!=pair.addr[1] ||
        xulu_twl_word(image+0x20c)!=pair.pages) return false;
    const bool had_overlay=found;
    uint8_t *save=malloc(BANK_SAVE_BYTES), *check=malloc(BANK_SAVE_BYTES);
    const bool bw=bw_title(image+12)!=NULL;
    const char *source=names.dsi;
    bool ok=save && check && regular_or_missing(names.dsi,&found);
    const bool create=ok && !found;
    if (create) {
        source=names.ds;
        ok=bw_clean_target(names.ds) && regular_or_missing(source,&found);
    }
    if (ok && found) {
        ok=read_save_prefix(source,save,BANK_SAVE_BYTES) &&
           matches_file(source,save,BANK_SAVE_BYTES,NULL);
        if (!ok) puts("Check 512 KiB save file.");
    } else if (ok && !bw) {
        memset(save,0xff,BANK_SAVE_BYTES);
    } else ok=false;
    if (ok && bw) {
        ok=bw_named_save(save,image+12) &&
            read_save_prefix(names.ds,check,BANK_SAVE_BYTES) &&
            matches_file(names.ds,check,BANK_SAVE_BYTES,NULL) && bw_named_save(check,image+12) &&
            irai_same_trainer(check,save);
    }
    if (ok) {
        enum bank_state a=bank_read_save(&d,&pair,0,check);
        enum bank_state b=bank_read_save(&d,&pair,1,check+BANK_BYTES);
        bool fresh=a==BANK_ERASED && b==BANK_ERASED;
        ok=a!=BANK_INVALID && b!=BANK_INVALID && (!fresh || first_bank_launch());
        if (bw && !had_overlay) {
            ok=ok && !create && (fresh || (a==BANK_DATA && b==BANK_DATA));
            for (unsigned i=0;ok && i<BANK_SAVE_BYTES;i++) ok=check[i]==0xff;
        }
    }
    if (ok && create && !bw) {
        // A missing DS file means a fresh save. Never fall back from a
        // malformed DSi file or overwrite a target that appeared meanwhile.
        ok=regular_or_missing(names.dsi,&found) && !found &&
           publish_file(names.dsi,save,BANK_SAVE_BYTES,false);
        source=names.dsi;
    }
    if (ok) ok=publish_file(BANK_OVERLAY,image,BANK_BYTES,false) &&
        matches_file(BANK_OVERLAY,image,BANK_BYTES,NULL) &&
        open_banks(&d,&confirmed) && !memcmp(&pair,&confirmed,sizeof(pair)) &&
        verified_overlay(&confirmed) && matches_file(source,save,BANK_SAVE_BYTES,NULL) &&
        journal_available(false);
    if (ok) {
        XULU_STEP("Restoring DSi save...");
        ok=bank_restore(&d,&pair,save,check);
    }
    free(save);
    free(check);
    return ok;
}

// Called only after staging, matching the bank image and verifying the shim.
// Use a separate long filename and refuse interrupted transactions.
bool irai_trial_begin(const char *cwd, const char *path, const uint8_t *code)
{
    struct bw_paths names;
    if (!bw_paths_for(&names,path)) return false;
    char target[XULU_SAVE_PATH_BYTES+4],name[XULU_SAVE_PATH_BYTES];
    if (!cwd) return false;
    if (!strncasecmp(cwd,"fat:/",5)) cwd+=4;
    if (*cwd!='/') return false;
    int n=snprintf(target,sizeof(target),"fat:%s%s%s",cwd,
                   cwd[strlen(cwd)-1]=='/'?"":"/",names.dsi);
    if (n<0 || (size_t)n>=sizeof(target)) return false;
    strcpy(name,target+4);
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    size_t bytes=xulu_bank_record(name,record);
    // Keep all three stock path copies intact. The optional trailer lets
    // writeback retain native overlay and title checks for a shared .SAV.
    if (shared_save) {
        if (!bytes || bytes+7>sizeof record) return false;
        memcpy(record+bytes,"TWL",3);
        memcpy(record+bytes+3,code,4);
        bytes+=7;
    }
    bool found;
    if (!bytes || !bw_clean_target(names.dsi) ||
        !regular_or_missing(target,&found)) return false;
    if (!bw_title(code)) {
        struct bank_device device;
        struct bank_pair pair;
        uint8_t head[32], mapped[32];
        uint8_t *snapshot=malloc(BANK_SAVE_BYTES);
        // A new launch only publishes ownership after both halves match the
        // disk file. An erased bank is never accepted here.
        bool ok=found && snapshot && read_save_prefix(path,head,sizeof head) &&
            !memcmp(head+12,code,4) && (head[18]==2 || head[18]==3) &&
            read_save_prefix(BANK_OVERLAY,mapped,sizeof mapped) &&
            !memcmp(mapped,head,sizeof head) && open_banks(&device,&pair) &&
            verified_overlay(&pair) &&
            bank_read_save(&device,&pair,0,snapshot)==BANK_DATA &&
            bank_read_save(&device,&pair,1,snapshot+BANK_BYTES)==BANK_DATA &&
            matches_file(target,snapshot,BANK_SAVE_BYTES,NULL);
        free(snapshot);
        return ok && create_record(record,bytes);
    }
    uint8_t *ds=malloc(BANK_SAVE_BYTES), *twl=malloc(BANK_SAVE_BYTES);
    bool ok=ds && twl && read_save_prefix(names.ds,ds,BANK_SAVE_BYTES) &&
        matches_file(names.ds,ds,BANK_SAVE_BYTES,NULL) && bw_named_save(ds,code);
    if (ok && !found) {
        ok=publish_file(target,ds,BANK_SAVE_BYTES,false) &&
           matches_file(target,ds,BANK_SAVE_BYTES,NULL);
    } else if (ok) {
        ok=read_save_prefix(target,twl,BANK_SAVE_BYTES) &&
           matches_file(target,twl,BANK_SAVE_BYTES,NULL) &&
           bw_named_save(twl,code) && irai_same_trainer(ds,twl);
    }
    if (ok) ok=regular_or_missing(names.note,&found);
    if (ok && found) {
        struct irai_restore_note note;
        ok=read_save_prefix(names.note,(uint8_t *)&note,sizeof(note)) &&
           matches_file(names.note,(const uint8_t *)&note,sizeof(note),NULL) &&
           irai_note_valid(&note,code,shared_save) && !unlink(names.note);
    }
    free(twl);
    free(ds);
    return ok && create_record(record,bytes);
}
#endif
#endif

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
    else {
        struct journal_snapshot owner;
        if (read_record(&owner) && xulu_parse_record(owner.bytes,record_bytes(&owner),name,&banked))
            puts(banked?"Pending 4 Mbit save":"Pending ordinary save");
        else puts("Empty or unknown record");
    }
    free(image);
}
#endif

static enum xulu_stage_result begin_banked(const char *rom, unsigned *overlay)
{
    XULU_STEP("Preparing 4 Mbit save...");
    char name[XULU_SAVE_PATH_BYTES], path[XULU_SAVE_PATH_BYTES+4];
    if (!xulu_stock_save_path(rom,name)) return XULU_STAGE_ERROR;
    uint8_t *image=malloc(BANK_BYTES);
    if (!image) return XULU_STAGE_ERROR;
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
    if (!ok) { free(image); puts("4 Mbit patch unavailable."); return XULU_STAGE_ERROR; }
    // A layout miss is the one recoverable case. Ask before recovering
    // files, changing the pair, or publishing the new owner's journal.
    if (patch==BANK_PATCH_MISS && !xulu_confirm_unpatched()) {
        free(image);
        return XULU_STAGE_CANCELLED;
    }
    snprintf(path,sizeof(path),"fat:%s",name);
    bool present;
    struct stat st;
    uint8_t *save=malloc(BANK_SAVE_BYTES), *check=malloc(BANK_SAVE_BYTES);
    XULU_STEP("Reading 4 Mbit save...");
    ok=save && check;
    if (!ok) puts("Not enough free RAM.");
    else if (!recover_previous(path,&present)) {
        puts("Check save and .xulu-old.");
        ok=false;
    }
    if (ok && present) {
        if (stat(path,&st)) {
            puts("Cannot check save size.");
            ok=false;
        } else if (st.st_size!=BANK_SAVE_BYTES) {
            puts("Need a 512 KiB save.");
            ok=false;
        } else {
            ok=read_save_prefix(path,save,BANK_SAVE_BYTES) &&
               matches_file(path,save,BANK_SAVE_BYTES,NULL);
            if (!ok) puts("Save read or recheck failed.");
        }
    } else if (ok) memset(save,0xff,BANK_SAVE_BYTES);
    if (ok && present) {
        struct diamond_slot slots[2];
        ok=check_image(game_code(image+12),save,slots);
        if (!ok) puts("Launch stopped.");
    }
    // Do not replace the old overlay until the backing data also checks out.
    if (ok) {
        XULU_STEP("Checking both save banks...");
        enum bank_state a=bank_read_save(&d,&pair,0,check);
        enum bank_state b=bank_read_save(&d,&pair,1,check+BANK_BYTES);
        bool fresh=a==BANK_ERASED && b==BANK_ERASED;
        ok=a!=BANK_INVALID && b!=BANK_INVALID &&
           (!fresh || (patch==BANK_PATCH_READY && first_bank_launch()));
        if (ok && fresh) XULU_STEP("Preparing empty banks...");
        if (!ok) {
            if (a==BANK_INVALID) puts("Bank 1 read or ECC failed.");
            if (b==BANK_INVALID) puts("Bank 2 read or ECC failed.");
            if (a==BANK_ERASED && b==BANK_ERASED) puts("Both save banks erased.");
            puts("Run nrioTool bank check.");
        }
    }
    // Reuse the verification buffer to compare the original ROM window.
    // Unmodified chunks stay on the ROM's own physical mapping.
    unsigned mask = 0;
    if (ok && patch == BANK_PATCH_READY) {
        XULU_STEP("Checking ROM overlay...");
        ok = read_bank_image(rom, check);
        if (!ok) puts("ROM reread failed.");
        for (unsigned i = 0; ok && i < 16; ++i)
            if (memcmp(image + i*BANK_CHUNK, check + i*BANK_CHUNK, BANK_CHUNK))
                mask |= 1u << i;
        if (ok && !(mask & 1)) {
            puts("No header patch found.");
            ok=false;
        }
    }
    if (ok && patch==BANK_PATCH_READY) {
        XULU_STEP("Updating SYSTEM.SDB...");
        ok=publish_file(BANK_OVERLAY,image,BANK_BYTES,false);
        if (!ok) puts("SYSTEM.SDB update failed.");
        else if (!matches_file(BANK_OVERLAY,image,BANK_BYTES,NULL)) {
            puts("SYSTEM.SDB reread failed.");
            ok=false;
        }
    }
    free(image);
    // All file writes have finished. Revalidate the live geometry and
    // both persisted addresses before allowing a raw bank restore.
    struct bank_pair confirmed;
    if (ok) {
        XULU_STEP("Rechecking bank addresses...");
        ok=open_banks(&d,&confirmed);
        if (ok && memcmp(&pair,&confirmed,sizeof(pair))) {
            puts("Bank addresses changed.");
            ok=false;
        }
        if (ok && patch==BANK_PATCH_READY) ok=verified_overlay(&confirmed);
    }
    if (ok) {
        XULU_STEP("Restoring both banks...");
        ok=bank_restore(&d,&pair,save,check);
        if (!ok) puts("Bank restore failed.");
    }
    free(check);
    free(save);
    if (!ok) return XULU_STAGE_ERROR;
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    const size_t size=xulu_bank_record(name,record);
    if (!create_record(record,size)) return XULU_STAGE_ERROR;
    *overlay=mask;
    return XULU_STAGE_READY;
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
    return xulu_stage_launch_save(rom,bus,selector,enhanced,&overlay)==XULU_STAGE_READY;
}

enum xulu_stage_result xulu_stage_launch_save(const char *rom, const struct xulu_sram_bus *bus,
                            unsigned selector, bool enhanced, unsigned *overlay)
{
    XULU_STEP("Checking save files...");
    *overlay=0;
    const bool standard = selector != 0 && selector != 4;
    char selected[XULU_SAVE_PATH_BYTES];
    if (standard && !xulu_stock_save_path(rom, selected)) {
        puts("Invalid game save path.");
        return XULU_STAGE_ERROR;
    }
    struct save_context c = {.bus = bus};
    char original[XULU_SAVE_PATH_BYTES];
    if (standard && enhanced && !shared_save) {
        const size_t length = strlen(selected);
        if (length + 4 >= sizeof(selected)) {
            puts("DSi save path too long.");
            return XULU_STAGE_ERROR;
        }
        strcpy(original, selected);
        strcpy(selected + length - 4, ".dsi.SAV");
        c.seed = original;
    }
    bool exists;
    if (!pending(&c, &exists)) return XULU_STAGE_ERROR;
    if (!exists && selector == 0) return XULU_STAGE_READY;
    bool banked=false;
    const bool unmatched = exists && !xulu_parse_record(c.owner.bytes,record_bytes(&c.owner),c.path,&banked);
    // A torn header can end before the first slash. It has no reliable
    // type, so do not move it into single-window recovery.
    if (unmatched) {
        const uint8_t *b=c.owner.bytes;
        unsigned len=b[0] | (unsigned)b[1]<<8;
        if (c.owner.size<6 || (len && len<=XULU_SAVE_PATH_BYTES && !memcmp(b,b+2,2) &&
            !memcmp(b,b+4,2) && c.owner.size<(off_t)(12+3*len))) {
            puts("Incomplete save record.");
            return XULU_STAGE_ERROR;
        }
    }
    if (banked) {
        if (unmatched || !finish_banked(&c,NULL)) {
            puts("4 Mbit save still pending.");
            return XULU_STAGE_ERROR;
        }
        exists=false;
        if (!selector) return XULU_STAGE_READY;
    }
    if (selector==4) {
#ifdef XULU_BRIDGE
        return XULU_STAGE_ERROR; // The bridge can finish saves but never stages a game.
#else
        if (enhanced) {
            puts("4 Mbit patch needs DS mode.");
            return XULU_STAGE_ERROR;
        }
        if (exists && !xulu_stage_native_save(NULL,bus,0)) return XULU_STAGE_ERROR;
        return begin_banked(rom,overlay);
#endif
    }
    // A pending record was just read from this directory. Only initial
    // save creation can require a new directory.
    if (!exists && mkdir("fat:/dsystem", 0777) && errno != EEXIST) return XULU_STAGE_ERROR;
    uint8_t *first = malloc(XULU_STOCK_SRAM_BYTES), *second = malloc(XULU_STOCK_SRAM_BYTES);
    if (!first || !second) {
        free(first);
        free(second);
        puts("Not enough memory for save.");
        return XULU_STAGE_ERROR;
    }
    enum xulu_save_result result;
    const char *phase = "save writeback";
    // Stock uDisk selects the ordinary menu save mode before XMenu
    // touches SRAM, including its snapshot of the previous title.
    // Keep that mode across readback and retries. The retail loader
    // selects the actual game's mode later, before entering the game.
    const bool uses_sram = exists || standard;
#ifdef XULU_MENU
    if (exists) XULU_STEP("Selecting save memory...");
#endif
    if (uses_sram && !xulu_sram_select_standard_eeprom(bus)) {
        puts("Could not initialize menu save mode.");
        free(first);
        free(second);
        return XULU_STAGE_ERROR;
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
            bool ok=same_record(&c);
            free(first);
            free(second);
            return ok ? XULU_STAGE_READY : XULU_STAGE_ERROR;
        }
    }
    if (unmatched) {
        phase = "SRAM recovery backup";
        result = keep_unmatched_save(&c, first, second)
                 ? XULU_SAVE_OK : XULU_SAVE_COMMIT_FAILED;
    } else {
        if (exists) XULU_STEP("Reading save memory...");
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
#ifndef XULU_BRIDGE
        if (blank == XULU_STOCK_SRAM_BYTES) puts("Save memory reads as empty.");
        if (!XULU_VERBOSE) puts("Keep the save files intact.\nCheck save status in nrioTool.");
        else
#else
        if (blank == XULU_STOCK_SRAM_BYTES) puts("Entire readback is FF.");
#endif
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
    return result == XULU_SAVE_OK ? XULU_STAGE_READY : XULU_STAGE_ERROR;
}
