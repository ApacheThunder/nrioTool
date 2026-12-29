#include <dirent.h>
#include <strings.h>
#include "save-snapshot.h"
#include "file-browser/save-export.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

_Static_assert((int)NRIO_SAVE_WINDOW == (int)BANK_BYTES, "unexpected window size");
struct capture {
    struct snapshot_result *result;
    uint8_t first[BANK_SAVE_BYTES], second[BANK_SAVE_BYTES], candidate[BANK_SAVE_BYTES];
    char report[4096];
    size_t used;
    bool failed;
};

static void note(struct capture *c, const char *name, long value)
{
    size_t space = sizeof c->report - c->used;
    int n = snprintf(c->report + c->used, space, "%s %ld\n", name, value);
    if (n < 0 || (size_t)n >= space)
        c->failed = true;
    else
        c->used += n;
}

// All destinations are fixed names below a newly created SD directory.
// Keep partial evidence on failure, but never publish an unverified .SAV.
static bool verify_sd(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "rb");
    bool ok = true;
    if (!f)
        return false;
    uint8_t block[1024];
    for (size_t pos = 0; ok && pos < size; pos += sizeof block) {
        size_t n = size - pos < sizeof block ? size - pos : sizeof block;
        ok = fread(block, 1, n, f) == n && !memcmp(block, (const uint8_t *)data + pos, n);
    }
    ok = ok && fgetc(f) == EOF && !ferror(f);
    return !fclose(f) && ok;
}

static bool save_sd(const char *folder, const char *name, const void *data, size_t size)
{
    char path[80];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, size, f) == size && !fflush(f) && !fsync(fileno(f));
    if (fclose(f) || !ok)
        return false;
    return verify_sd(path, data, size);
}

static bool keep(struct capture *c, const char *name, const void *data, size_t size)
{
    if (!save_sd(c->result->folder, name, data, size)) {
        note(c, name, -1);
        c->failed = true;
        return false;
    }
    note(c, name, size);
    ++c->result->files;
    return true;
}

// Returns zero for an absent or empty file. A read error suppresses export.
static size_t capture_file(struct capture *c, const char *src, const char *name)
{
    FILE *f = fopen(src, "rb");
    if (!f && errno == ENOENT) {
        note(c, src, 0);
        return 0;
    }
    if (f) {
        size_t n = fread(c->first, 1, BANK_SAVE_BYTES, f);
        bool ok = fgetc(f) == EOF && !ferror(f) && feof(f);
        if (!fclose(f) && ok) {
            note(c, src, n);
            return keep(c, name, c->first, n) ? n : 0;
        }
    }
    ++c->result->warnings;
    note(c, src, -1);
    return 0;
}

static bool uniform(const uint8_t *data, size_t n, uint8_t byte)
{
    while (n--)
        if (*data++ != byte)
            return false;
    return true;
}

static void capture_memory(struct capture *c, const struct bank_device *d,
                           const struct bank_pair *pair, unsigned index)
{
    static const char *names[][2] = {
        {"LOW0.BIN", "LOW1.BIN"}, {"HIGH0.BIN", "HIGH1.BIN"}, {"SRAM0.BIN", "SRAM1.BIN"}};
    int states[2];
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint8_t *buf = pass ? c->second : c->first;
        states[pass] =
            index == 2 ? (int)(d ? nrio_read_save_window(buf) : nrio_read_raw_window(buf))
                       : (int)bank_read(d, pair, index, buf);
        if (states[pass])
            keep(c, names[index][pass], buf, BANK_BYTES);
        else
            note(c, names[index][pass], -2);
    }
    if (!states[0] || states[0] != states[1] || memcmp(c->first, c->second, BANK_BYTES)) {
        ++c->result->warnings;
        note(c, "Failed or unstable memory index", index);
    } else if (index == 2) {
        c->result->stable_sram = true;
    } else {
        c->result->banks[index] = states[0];
        memcpy(c->candidate + index * BANK_BYTES, c->first, BANK_BYTES);
    }
}

static void collect(struct capture *c, const struct bank_device *d, const char *comparison)
{
    struct snapshot_result *r = c->result;
    size_t n = capture_file(c, "cart:/dsystem/lastsave.sdb", "LASTSAVE.SDB");
    if (n && !(n == 512 && uniform(c->first, n, 0))) {
        if (!xulu_parse_record(c->first, n, r->owner, &r->banked)) {
            ++r->warnings;
            r->owner[0] = 0;
            r->banked = false;
            note(c, "Invalid journal", 1);
        }
    }
    note(c, "Banked owner", r->banked);
    const char *selected = *r->owner ? r->owner : comparison;
    if (!*r->owner && selected)
        note(c, "Comparison only", 1);
    bool disk_saved = false;
    if (selected && selected[0] == '/' && strlen(selected) < XULU_SAVE_PATH_BYTES) {
        char path[XULU_SAVE_PATH_BYTES + 32];
        snprintf(path, sizeof path, "cart:%s", selected);
        size_t bytes = capture_file(c, path, "SAVE00.BIN");
        disk_saved = bytes == BANK_SAVE_BYTES;
        if (r->banked && bytes && bytes != BANK_SAVE_BYTES)
            ++r->warnings;
        strcat(path, ".xulu-4m-bak");
        capture_file(c, path, "SAVE01.BIN");
    }
    struct bank_pair pair = {0};
    size_t db = capture_file(c, "cart:/dsystem/savetype.sdb", "SAVETYPE.SDB");
    bool mapped = db && bank_lookup(d, &pair);
    size_t overlay = capture_file(c, "cart:/dsystem/system.sdb", "SYSTEM.SDB");
    uint32_t header[4];
    bool verified = false;
    if (mapped) {
        note(c, "Low bank address", pair.addr[0]);
        note(c, "High bank address", pair.addr[1]);
        note(c, "Pages per block", pair.pages);
        if (overlay == BANK_BYTES) {
            memcpy(header, c->first + 0x200, sizeof header);
            verified = header[0] == 0xe012e00e && header[1] == pair.addr[0] &&
                       header[2] == pair.addr[1] && header[3] == pair.pages && bank_verify_worker();
        }
        capture_memory(c, d, &pair, 0);
        capture_memory(c, d, &pair, 1);
    } else {
        note(c, "No validated bank pair", 1);
        if (r->banked)
            ++r->warnings;
    }
    capture_memory(c, d, &pair, 2);
    note(c, "Low bank (0 unknown, 1 erased, 2 data)", r->banks[0]);
    note(c, "High bank (0 unknown, 1 erased, 2 data)", r->banks[1]);
    note(c, "Stable SRAM", r->stable_sram);
    note(c, "Verified overlay", verified);
    // Compare only the verified disk copy on SD. The second SRAM buffer
    // can be reused after the two independent reads have agreed.
    if (disk_saved && r->stable_sram && !c->failed) {
        char path[80];
        snprintf(path, sizeof path, "%s/SAVE00.BIN", r->folder);
        FILE *f = fopen(path, "rb");
        if (f) {
            bool ok = fread(c->second, 1, BANK_SAVE_BYTES, f) == BANK_SAVE_BYTES && !ferror(f);
            if (!fclose(f) && ok) {
                nrio_compare_progress(&r->review, c->second, c->first);
                note(c, nrio_review_label(r->review.state), 1);
                if (r->review.diamond) {
                    note(c, "Disk sequence", r->review.disk.sequence);
                    note(c, "Disk seconds", r->review.disk.seconds);
                    note(c, "SRAM sequence", r->review.ram.sequence);
                    note(c, "SRAM seconds", r->review.ram.seconds);
                }
            } else
                ++r->warnings;
        } else
            ++r->warnings;
    }
    if (!r->banked || r->warnings || c->failed)
        return;
    // Two populated banks provide no active-window marker. Allow a copy
    // only when the whole on-disk image and one SRAM half agree exactly.
    if (verified && r->stable_sram && r->banks[0] == BANK_DATA && r->banks[1] == BANK_DATA) {
        char disk[80];
        snprintf(disk, sizeof disk, "%s/SAVE00.BIN", r->folder);
        bool matches = verify_sd(disk, c->candidate, BANK_SAVE_BYTES);
        bool known = !memcmp(c->first, c->candidate, BANK_BYTES) ||
                     !memcmp(c->first, c->candidate + BANK_BYTES, BANK_BYTES);
        note(c, "Disk matches both banks", matches);
        note(c, "SRAM matches a bank", known);
        if (!matches || !known) {
            ++r->warnings;
            return;
        }
        r->matched_disk = true;
    } else if (verified && r->stable_sram &&
               ((r->banks[0] == BANK_ERASED && r->banks[1] == BANK_DATA) ||
                (r->banks[1] == BANK_ERASED && r->banks[0] == BANK_DATA)) &&
               !uniform(c->first, BANK_BYTES, 255) && !uniform(c->first, BANK_BYTES, 0)) {
        memcpy(c->candidate + (r->banks[1] == BANK_ERASED ? BANK_BYTES : 0), c->first, BANK_BYTES);
    } else {
        note(c, "Ambiguous ownership or layout, raw files only", 1);
        ++r->warnings;
        return;
    }
    if (keep(c, "EXPORT.TMP", c->candidate, BANK_SAVE_BYTES)) {
        char from[80], to[80];
        snprintf(from, sizeof from, "%s/EXPORT.TMP", r->folder);
        snprintf(to, sizeof to, "%s/EXPORT.SAV", r->folder);
        if (rename(from, to) || !verify_sd(to, c->candidate, BANK_SAVE_BYTES))
            c->failed = true;
        else
            r->exported = true;
    }
}

static bool snapshot(struct snapshot_result *r, const struct bank_device *d, const char *comparison)
{
    *r = (struct snapshot_result){0};
    struct capture *c = calloc(1, sizeof *c);
    if (!c)
        return false;
    c->result = r;
    bool ok = false;
    for (unsigned i = 0; i < 1000; ++i) {
        char folder[48];
        snprintf(folder, sizeof folder, "sd:/SNAP%03u", i);
        if (mkdir(folder, 0777)) {
            if (errno == EEXIST)
                continue;
            break;
        }
        strcpy(r->folder, folder);
        if (d) {
            collect(c, d, comparison);
        } else {
            note(c, "Raw SRAM only", 1);
            capture_memory(c, NULL, NULL, 2);
            note(c, "Stable SRAM", r->stable_sram);
            if (r->files != 2) c->failed = true;
        }
        note(c, "EXPORT.SAV", r->exported);
        note(c, "Warnings", r->warnings);
        note(c, "Incomplete", c->failed);
        ok = save_sd(c->result->folder, "REPORT.TXT", c->report, c->used) && !c->failed;
        break;
    }
    free(c);
    return ok;
}

bool nrio_snapshot(struct snapshot_result *r, const struct bank_device *d, const char *comparison)
{
    return d && snapshot(r, d, comparison);
}

bool nrio_snapshot_sram(struct snapshot_result *r)
{
    return snapshot(r, NULL, NULL);
}

// Only called after the user confirms the reviewed candidate. No source
// filename is reused and an interrupted write leaves just a temporary file.
bool nrio_save_candidate(const struct save_review *r, const uint8_t *data, char folder[48])
{
    if (!data || !r->eligible || r->state != REVIEW_NEWER || r->exported)
        return false;
    struct snapshot_result out = {0};
    for (unsigned i = 0; i < 1000; ++i) {
        snprintf(out.folder, sizeof out.folder, "sd:/REC%03u", i);
        if (mkdir(out.folder, 0777)) {
            if (errno == EEXIST)
                continue;
            return false;
        }
        bool ok = save_sd(out.folder, "COPY.TMP", data, BANK_SAVE_BYTES);
        char from[80], to[80];
        snprintf(from, sizeof from, "%s/COPY.TMP", out.folder);
        snprintf(to, sizeof to, "%s/COPY.SAV", out.folder);
        if (!ok || rename(from, to) || !verify_sd(to, data, BANK_SAVE_BYTES))
            return false;
        strcpy(folder, out.folder);
        return true;
    }
    return false;
}

// The reference is never uploaded to the cart. Keep two verified copies so
// damage to the SD baseline is not reported as a change in battery-backed RAM.
static enum retention_result retention(bool capture, char folder[48], uint8_t *window,
                                        struct retention_report *report)
{
    uint8_t *second = window + BANK_BYTES;
    if (!nrio_read_raw_window(window) || !nrio_read_raw_window(second))
        return RETAIN_ERROR;
    if (memcmp(window, second, BANK_BYTES)) return RETAIN_UNSTABLE;
    report->uniform_now=uniform(window,BANK_BYTES,*window);
    if (capture && report->uniform_now) return RETAIN_UNIFORM;

    DIR *dir = opendir("sd:/");
    if (!dir) return RETAIN_ERROR;
    int last = -1;
    errno = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *s = entry->d_name;
        if (strlen(s) == 7 && !strncasecmp(s, "BATT", 4) && strspn(s + 4, "0123456789") == 3) {
            int id = atoi(s + 4);
            if (id > last) last = id;
        }
    }
    int failed = errno;
    if (closedir(dir) || failed) return RETAIN_ERROR;
    if (capture) ++last;
    if (last < 0 || last > 999) return RETAIN_ERROR;
    snprintf(folder, 48, "sd:/BATT%03d", last);
    if (capture) {
        if (mkdir(folder, 0777) || !save_sd(folder, "RAM0.BIN", window, BANK_BYTES) ||
            !save_sd(folder, "RAM1.BIN", second, BANK_BYTES)) return RETAIN_ERROR;
        return RETAIN_CAPTURED;
    }
    char path[64];
    snprintf(path, sizeof path, "%s/RAM0.BIN", folder);
    FILE *f = fopen(path, "rb");
    if (!f) return RETAIN_ERROR;
    bool ok = fread(second, 1, BANK_BYTES, f) == BANK_BYTES && fgetc(f) == EOF && !ferror(f);
    if (fclose(f) || !ok || uniform(second, BANK_BYTES, *second)) return RETAIN_ERROR;
    snprintf(path, sizeof path, "%s/RAM1.BIN", folder);
    if (!verify_sd(path, second, BANK_BYTES)) return RETAIN_ERROR;
    for (unsigned i=0;i<BANK_BYTES;++i) {
        unsigned diff=window[i]^second[i];
        if (!diff) continue;
        if (!report->changed_bytes) report->first_byte=i;
        ++report->changed_bytes;
        while (diff) {
            ++report->changed_bits;
            diff &= diff-1;
        }
    }
    return report->changed_bytes ? RETAIN_CHANGED : RETAIN_SAME;
}

enum retention_result nrio_retention(bool capture, char folder[48], struct retention_report *report)
{
    folder[0] = 0;
    *report=(struct retention_report){0};
    uint8_t *window = malloc(2 * BANK_BYTES);
    if (!window) return RETAIN_ERROR;
    enum retention_result result = retention(capture, folder, window, report);
    free(window);
    return result;
}
