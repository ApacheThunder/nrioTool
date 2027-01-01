#include "bank-setup.h"
#include "common/assets/bundle-assets.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

uint32_t nrio_update_crc32(uint32_t, const uint8_t *, size_t);

#define DIR_CART "cart:/DSYSTEM/"
#define DB DIR_CART "savetype.sdb"
#define NEW DIR_CART "BANKNEW.TMP"
#define OLD DIR_CART "BANKOLD.BAK"
#define JOURNAL DIR_CART "LASTSAVE.SDB"
#define OVERLAY DIR_CART "SYSTEM.SDB"

// 0 is reserved for confirmed absence. Treat directories and I/O errors as conflicts.
static int info(const char *name, size_t *n)
{
    struct stat st;
    if (stat(name, &st))
        return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode) || st.st_size < 0)
        return -1;
    if (n)
        *n = st.st_size;
    return 1;
}

static bool same(const char *path, const void *bytes, size_t n)
{
    static uint8_t buf[4096];
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    const uint8_t *p = bytes;
    bool ok = true;
    while (ok && n) {
        size_t take = n < sizeof buf ? n : sizeof buf;
        ok = fread(buf, 1, take, f) == take && !memcmp(buf, p, take);
        p += take;
        n -= take;
    }
    ok = ok && fgetc(f) == EOF && !ferror(f);
    return !fclose(f) && ok;
}

#ifndef NRIO_BANK_INSPECT_ONLY
static bool write_new(const char *path, const void *data, size_t n)
{
    if (info(path, NULL) != 0)
        return false;
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, n, f) == n && !fflush(f) && !fsync(fileno(f));
    return !fclose(f) && ok && same(path, data, n);
}

#endif

static bool journal_idle(void)
{
    static const uint8_t zeros[512];
    const char *side[] = {JOURNAL ".xulu-old",
                          JOURNAL ".xulu-new",
                          OVERLAY ".xulu-old",
                          OVERLAY ".xulu-new",
                          DIR_CART "X4NEW20.TMP",
                          DIR_CART "X4OLD20.BAK"};
    for (unsigned i = 0; i < sizeof side / sizeof *side; i++)
        if (info(side[i], NULL) != 0)
            return false;
    size_t n = 0;
    int have = info(JOURNAL, &n);
    return !have || (have == 1 && (n == 0 || n == 512) && same(JOURNAL, zeros, n));
}

static bool save_idle(void)
{
    return info(OVERLAY, NULL) == 0 && journal_idle();
}

static bool idle(void)
{
    return info(OLD, NULL) == 0 && save_idle();
}

static bool original(const struct bank_job *j)
{
    return j->starter ? info(DB, NULL) == 0 : same(DB, j->db, j->bytes);
}

static bool pattern(uint8_t *out)
{
    return nrio_asset_slice(NRIO_ASSET_XMENU, 0x8ab3c, out, BANK_BYTES) &&
           (nrio_update_crc32(UINT32_MAX, out, BANK_BYTES) ^ UINT32_MAX) == 0x34f51407u;
}

void bank_job_free(struct bank_job *j)
{
    free(j->db);
    free(j->image);
    free(j->pattern);
    free(j->work);
    *j = (struct bank_job){0};
}

// A NULL result is the only state in which setup can be offered.
const char *bank_inspect(const struct bank_device *d, struct bank_job *j, bank_progress_fn progress)
{
    *j = (struct bank_job){0};
    if (!bank_geometry_ok(d))
        return "Unsupported NAND layout.";
    struct stat st;
    if (stat("cart:/DSYSTEM", &st) || !S_ISDIR(st.st_mode))
        return "Install menu files first.";
    int have = info(DB, &j->bytes);
    if (have < 0)
        return "Cannot read SAVETYPE.SDB.";
    j->starter = !have;
    uint32_t crc = 0;
    if (j->starter && !nrio_asset_info(NRIO_ASSET_SAVETYPE, &j->bytes, &crc))
        return "No starter database.";
    if (!j->bytes || j->bytes % 8 || j->bytes > BANK_BYTES)
        return "Invalid database size.";
    j->db = malloc(j->bytes + 16);
    j->work = malloc(BANK_SAVE_BYTES);
    if (!j->db || !j->work)
        return "Insufficient memory.";
    if (j->starter) {
        if (!nrio_asset_expand(NRIO_ASSET_SAVETYPE, j->db, j->bytes))
            return "Starter database failed.";
    } else {
        FILE *f = fopen(DB, "rb");
        if (!f)
            return "Database open failed.";
        bool ok = fread(j->db, 1, j->bytes, f) == j->bytes && !ferror(f);
        if (fclose(f) || !ok || !original(j))
            return "Unstable database.";
    }
    struct bank_pair p;
    enum registration reg = bank_registration(d, j->db, j->bytes, &p);
    if (reg == CONFLICT)
        return "Bank records conflict.\nKeep database and saves.";
    if (reg == REGISTERED) {
        j->plan.pair = p;
        if (!bank_review_registered(d, j))
            return "Registered pair needs review.\nDo not reallocate.";
        if (!original(j)) return "Database changed. Stop.";
        if (info(NEW, NULL) != 0)
            return "Registered. Staging file found.";
        if (j->states[0] == BANK_ERASED && j->states[1] == BANK_ERASED) {
            if (!journal_idle()) return "Both banks empty. Save pending.\nKeep SRAM and journal.";
            return "Empty banks. No move needed.\nCheck your .SAV backup.\nLaunch with updated XuluMenu.";
        }
        if (j->states[0] == BANK_ERASED || j->states[1] == BANK_ERASED)
            return "Registered. One bank erased.\nPreserve SRAM and journal.";
        return "Registered. Both reads match.\nBank ECC verified.";
    }
    if (info(NEW, NULL) != 0 || info(OLD, NULL) != 0)
        return "Prior setup files found.";
    if (!idle())
        return "Check pending save or overlay.";
    if (j->bytes > SETUP_DB_MAX)
        return "Database is full.";
    // Do not append to a damaged table masquerading as ordinary game rows.
    for (size_t k = 0; k < j->bytes; k += 8) {
        uint32_t row[2];
        memcpy(row, j->db + k, 8);
        if (!row[0] || row[0] == UINT32_MAX || row[1] > 4 || (row[0] >> 16) == 0xfeef)
            return "Unknown database records.";
    }
    j->image = malloc(SETUP_REGION);
    j->pattern = malloc(BANK_BYTES);
    if (!j->image || !j->pattern)
        return "Insufficient memory.";
    if (!pattern(j->pattern))
        return "Check bundled bank pattern.";
    if (!bank_capture_region(d, j->image, false, progress) ||
        !bank_capture_region(d, j->image, true, progress))
        return "NAND or FTL read mismatch.";
    uint32_t possible_save;
    if (!bank_plan_empty(d, j->image, &j->plan, &possible_save)) {
#if !defined(NRIO_BANK_INSPECT_ONLY) && (!defined(NRIO_BANK_REPLACE) || defined(NRIO_BANK_SETUP))
        if (!possible_save && !j->plan.blank && bank_plan_legacy(d,j->image,&j->plan)) {
            j->legacy=true;
            return NULL;
        }
#endif
        // A partial plan is neither a registered pair nor an offer to repair.
        unsigned blank = j->plan.blank;
        j->plan = (struct bank_plan){0};
        if (possible_save) {
            snprintf(j->review, sizeof j->review, "Possible old save at %08lX.\nKeep the original SAVETYPE.SDB.",
                     (unsigned long)possible_save);
            return "No safe pair. Data preserved.";
        }
        if (blank < 2)
            return blank ? "Only one empty bank area.\nSetup needs two. Data kept."
                         : "No empty bank areas.\nSetup needs two. Data kept.";
        return "Cannot verify bank layout.\nData preserved.";
    }
    return NULL;
}

#ifndef NRIO_BANK_INSPECT_ONLY
static bool backup_files(struct bank_job *j, bool create)
{
    char file[64];
    if (!j->backup[0])
        return false;
    snprintf(file, sizeof file, "%s/WINDOW.BIN", j->backup);
    if (create ? !write_new(file, j->image, SETUP_REGION) : !same(file, j->image, SETUP_REGION))
        return false;
    snprintf(file, sizeof file, "%s/%s", j->backup, j->starter ? "STARTER.SDB" : "ORIGINAL.SDB");
    if (create ? !write_new(file, j->db, j->bytes) : !same(file, j->db, j->bytes))
        return false;
    snprintf(file, sizeof file, "%s/PLAN.BIN", j->backup);
    return create ? write_new(file, &j->plan, sizeof j->plan)
                  : same(file, &j->plan, sizeof j->plan);
}

bool bank_backup(struct bank_job *j)
{
    for (unsigned i = 0; i < 1000; i++) {
        snprintf(j->backup, sizeof j->backup, "sd:/BANK%03u", i);
        if (!mkdir(j->backup, 0777))
            return backup_files(j, true);
        if (errno != EEXIST)
            break;
    }
    j->backup[0] = 0;
    return false;
}

#if !defined(NRIO_BANK_REPLACE) || defined(NRIO_BANK_SETUP)
// BANKOLD.BAK is expected only after moving an existing database.
static bool preserved_database(const struct bank_job *j)
{
    return j->starter ? info(OLD, NULL) == 0 : same(OLD, j->db, j->bytes);
}

// Used both at publication and on a fresh read-only mount. Checking just
// the two registration records misses corruption in unrelated game rows.
bool bank_verify_install(const struct bank_device *d, struct bank_job *j)
{
    struct bank_pair pair;
    if (!j || !j->db || !j->work || !j->image || !j->bytes || j->bytes > SETUP_DB_MAX ||
        !bank_geometry_ok(d) || d->data_base != j->plan.data_base || d->table != j->plan.table)
        return false;
    return info(NEW, NULL) == 0 && save_idle() &&
           same(DB, j->db, j->bytes + 16) && preserved_database(j) &&
           bank_lookup(d, &pair) && !memcmp(&pair, &j->plan.pair, sizeof pair) &&
           bank_pair_check(d, &pair, j->states, j->work) &&
           j->states[0] == BANK_DATA && j->states[1] == BANK_DATA &&
           backup_files(j, false);
}

const char *bank_install(const struct bank_device *d, struct bank_job *j, bank_progress_fn progress)
{
    struct bank_plan plan;
    struct bank_pair pair;
    if (!j->db || !j->image || !j->pattern || !j->work || j->bytes > SETUP_DB_MAX ||
        bank_registration(d, j->db, j->bytes, &pair) != UNREGISTERED ||
        (j->legacy ? (!j->legacy_confirmed || !bank_plan_legacy(d,j->image,&plan)) :
                     !bank_plan_empty(d,j->image,&plan,NULL)) || memcmp(&plan, &j->plan, sizeof plan) ||
        !backup_files(j, false) || !idle() || info(NEW, NULL) != 0 || !original(j) ||
        !pattern(j->pattern) || !bank_capture_region(d, j->image, true, progress))
        return "Preflight changed. Stopped.";
    uint32_t rows[] = {0xfeefab01u, plan.pair.addr[0], 0xfeefab02u, plan.pair.addr[1]};
    memcpy(j->db + j->bytes, rows, sizeof rows);
    // The staged file also keeps an interrupted qualification from being
    // mistaken for a fresh setup on the following boot.
    if (!write_new(NEW, j->db, j->bytes + 16) || !original(j) || !idle() ||
        !bank_capture_region(d, j->image, true, progress))
        return "Stage failed. Keep backup.";
    // The last full-window scan takes time. Recheck the SD evidence and
    // staged registration after it, before issuing the first raw erase.
    if (!backup_files(j, false) || !idle() || !original(j) ||
        !same(NEW, j->db, j->bytes + 16))
        return "Staging changed. No bank erase.";
    if (!bank_qualify_empty(d, &plan, j->pattern, j->work, progress, j->legacy ? j->image : NULL))
        return "Bank test failed.\nKeep BANKNEW.TMP and SD copy.";
    // Verify the entire reserved window, including the six areas that
    // must have stayed unchanged. Only the new pair may differ.
    if (!bank_verify_region(d, &plan, j->image, progress))
        return "Window verify failed.";
    if (!backup_files(j, false))
        return "SD backup changed. Not registered.";
    if (!idle() || !original(j) || !same(NEW, j->db, j->bytes + 16))
        return "Database changed. Stopped.";
    if (progress)
        progress("Registering pair", 2);
    if (!j->starter && rename(DB, OLD))
        return "Cannot preserve database.";
    // Recheck both sides of the rename gap. Never overwrite a file
    // that appeared there, or promote an unverified rollback copy.
    if (info(DB, NULL) != 0 || !preserved_database(j) || !save_idle() ||
        !same(NEW, j->db, j->bytes + 16) || rename(NEW, DB)) {
        if (!j->starter && info(DB, NULL) == 0 && preserved_database(j)) {
            if (rename(OLD, DB) || !original(j))
                return "Rollback failed. Keep backup.";
        }
        return "Publish failed. Keep backup.";
    }
    if (!bank_verify_install(d, j))
        return "Post-check failed. Keep backup.";
    return NULL;
}

#endif
#endif

#ifdef NRIO_BANK_REPLACE
#include "bank-replace.inc"
#endif
