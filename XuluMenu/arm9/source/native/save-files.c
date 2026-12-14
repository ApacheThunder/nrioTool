#include "save-files.h"
#include "save-record.h"
#include "save-session.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "compact-stdio.h"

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

static bool stock_record_path(char path[XULU_SAVE_PATH_BYTES])
{
    uint8_t record[XULU_SAVE_RECORD_BYTES];
    FILE *file = fopen(journal, "rb");
    if (!file) return false;
    size_t n = fread(record, 1, sizeof(record), file);
    bool ok = !ferror(file);
    if (fclose(file)) ok = false;
    return ok && xulu_stock_save_parse(record, n, path);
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
    (void)fread(out, 1, bytes, file);
    // Only the first window is loaded. The disk copy can have a longer tail.
    bool ok = !ferror(file);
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

#ifndef XULU_STANDALONE_TWL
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

bool xulu_stage_native_save(const char *rom, const struct xulu_sram_bus *bus, unsigned selector)
{
    return xulu_stage_game_save(rom, bus, selector, false);
}

bool xulu_stage_game_save(const char *rom, const struct xulu_sram_bus *bus,
                          unsigned selector, bool enhanced)
{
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
    // A valid stock "/" record denotes the ordinary 256 KiB SRAM
    // window, regardless of the previous title. The record decoder
    // does not accept the "\" prefix used for banked saves.
    const bool unmatched = exists && !stock_record_path(c.path);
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
#ifdef XULU_STANDALONE_TWL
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
        result = exists ? xulu_save_finish(&io, first, second, XULU_STOCK_SRAM_BYTES)
                        : XULU_SAVE_OK;
    }
    if (result == XULU_SAVE_OK && !standard) {
        // A no-save or banked-save entry can still boot. Never replace
        // its .SAV with a standard one-bank capture.
        if (selector == 4) puts("Banked save file left alone.");
    } else if (result == XULU_SAVE_OK) {
        strcpy(c.path, selected);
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
