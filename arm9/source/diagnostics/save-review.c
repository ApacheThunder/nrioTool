#include "save-review.h"
#include "save-snapshot.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../../../XuluMenu/arm9/source/native/diamond-integrity.h"

static bool filled(const uint8_t *p, size_t n, uint8_t value)
{
    while (n--)
        if (*p++ != value)
            return false;
    return true;
}

static bool stamp(const uint8_t *p, struct save_stamp *s)
{
    if (!diamond_block_valid(p, DIAMOND_GENERAL, 0) || p[0x88] >= 60 || p[0x89] >= 60 || filled(p + 0x64, 20, 0) ||
        filled(p + 0x64, 20, 255))
        return false;
    const uint8_t *f = p + DIAMOND_GENERAL - DIAMOND_FOOTER;
    s->generation = diamond_word(f);
    s->sequence = diamond_word(f + 4);
    s->seconds = (p[0x86] + 256u * p[0x87]) * 3600u + p[0x88] * 60u + p[0x89];
    return true;
}

const char *nrio_review_label(enum progress_state state)
{
    switch (state) {
    case REVIEW_NEWER:
        return "Possible newer SRAM progress";
    case REVIEW_SAME:
        return "SRAM matches disk";
    case REVIEW_DIFFERENT:
        return "Different trainer";
    case REVIEW_CONFLICT:
        return "Cannot establish freshness";
    case REVIEW_UNSTABLE:
        return "Missing or unstable reads";
    default:
        return "No supported comparison";
    }
}

void nrio_compare_progress(struct save_review *r, const uint8_t *disk, const uint8_t *ram)
{
    *r = (struct save_review){0};
    if (filled(ram, BANK_BYTES, 255) || filled(ram, BANK_BYTES, 0))
        return;
    bool same = !memcmp(ram, disk, BANK_BYTES) || !memcmp(ram, disk + BANK_BYTES, BANK_BYTES);
    if (same)
        r->state = REVIEW_SAME;
    if (!stamp(ram, &r->ram))
        return;
    bool have = false, newer = true;
    for (unsigned i = 0; i < 2; i++) {
        const uint8_t *part = disk + i * BANK_BYTES;
        if (filled(part, BANK_BYTES, 255))
            continue;
        struct save_stamp s;
        if (!stamp(part, &s) || (have && s.generation != r->disk.generation)) {
            r->state = REVIEW_CONFLICT;
            return;
        }
        if (memcmp(part + 0x64, ram + 0x64, 20)) {
            r->state = REVIEW_DIFFERENT;
            return;
        }
        if (!have || s.sequence > r->disk.sequence)
            r->disk = s;
        have = true;
        if (s.generation != r->ram.generation || s.sequence >= r->ram.sequence ||
            s.seconds >= r->ram.seconds || r->ram.sequence == UINT32_MAX)
            newer = false;
    }
    if (!have)
        return;
    r->diamond = true;
    r->state = same ? REVIEW_SAME : newer ? REVIEW_NEWER : REVIEW_CONFLICT;
}

static bool load(const char *folder, const char *file, uint8_t *out, size_t n)
{
    char path[80];
    snprintf(path, sizeof path, "%s/%s", folder, file);
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool ok = fread(out, 1, n, f) == n && fgetc(f) == EOF && !ferror(f);
    return !fclose(f) && ok;
}

static bool absent(const char *folder, const char *name)
{
    char path[80];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    struct stat st;
    return stat(path, &st) != 0 && errno == ENOENT;
}

static bool folder_name(const char *s)
{
    if (!strncmp(s, "sd:/SNAP", 8) && strlen(s) == 11)
        s += 8;
    else if (!strncmp(s, "sd:/DIA", 7) && strlen(s) == 9)
        s += 7;
    else
        return false;
    return strspn(s, "0123456789") == strlen(s);
}

uint8_t *nrio_review_folder(const char *folder, struct save_review *r)
{
    *r = (struct save_review){.state = REVIEW_UNSTABLE};
    if (!folder_name(folder))
        return NULL;
    uint8_t *disk = malloc(3 * BANK_SAVE_BYTES);
    if (!disk)
        return NULL;
    uint8_t *ram = disk + BANK_SAVE_BYTES, *tmp = ram + BANK_BYTES;
    if (!load(folder, "SRAM0.BIN", ram, BANK_BYTES) ||
        !load(folder, "SRAM1.BIN", tmp, BANK_BYTES) || memcmp(tmp, ram, BANK_BYTES))
        goto done;
    if (!load(folder, "SAVE00.BIN", disk, BANK_SAVE_BYTES)) {
        r->state = REVIEW_UNKNOWN;
        goto done;
    }
    nrio_compare_progress(r, disk, ram);
    if (!absent(folder, "LASTSAVE.SDB")) {
        char name[80], owner[XULU_SAVE_PATH_BYTES];
        snprintf(name, sizeof name, "%s/LASTSAVE.SDB", folder);
        FILE *f = fopen(name, "rb");
        if (!f)
            goto done;
        size_t n = fread(tmp, 1, XULU_SAVE_RECORD_BYTES, f);
        bool banked = false;
        bool ok = !ferror(f) && xulu_parse_record(tmp, n, owner, &banked);
        if (fclose(f) || !ok || !banked)
            goto done;
        // Check the journal path against the captured file listing. Earlier
        // DiaSnap reports used fat: while nrioTool uses cart:.
        snprintf(name, sizeof name, "%s/REPORT.TXT", folder);
        f = fopen(name, "rb");
        if (!f)
            goto done;
        size_t bytes = fread(tmp, 1, 4096, f);
        ok = !ferror(f) && bytes < 4096;
        if (fclose(f) || !ok)
            goto done;
        tmp[bytes] = 0;
        char line[XULU_SAVE_PATH_BYTES + 64];
        snprintf(line, sizeof line, "\ncart:%s 524288\n", owner);
        bool matches = strstr((char *)tmp, line) != NULL;
        snprintf(line, sizeof line, "\nfat:%s status=0 bytes=0\n", owner);
        if (!matches && !strstr((char *)tmp, line)) {
            r->state = REVIEW_CONFLICT;
            goto done;
        }
        r->pending = true;
    }
    if (r->state != REVIEW_NEWER || !r->diamond)
        goto done;
    // Only prepare an optional SD copy for a single next save and an
    // unambiguous target: an erased physical half or a wholly blank disk half.
    if (r->ram.sequence - r->disk.sequence != 1)
        goto done;
    if (!load(folder, "SYSTEM.SDB", tmp, BANK_BYTES) || memcmp(tmp + 12, "ADAE", 4))
        goto done;
    const char *files[][2] = {{"LOW0.BIN", "LOW1.BIN"}, {"HIGH0.BIN", "HIGH1.BIN"}};
    unsigned targets = 0;
    for (unsigned i = 0; i < 2; i++) {
        if (!load(folder, files[i][0], tmp, BANK_BYTES) ||
            !load(folder, files[i][1], tmp + BANK_BYTES, BANK_BYTES) ||
            memcmp(tmp, tmp + BANK_BYTES, BANK_BYTES)) {
            r->state = REVIEW_UNSTABLE;
            goto done;
        }
        if (filled(tmp, BANK_BYTES, 255)) {
            r->target = i;
            ++targets;
        } else if (memcmp(tmp, disk + i * BANK_BYTES, BANK_BYTES))
            goto done;
    }
    if (targets != 1)
        goto done;
    // A populated disk slot can be checked against the original export,
    // but never displace it to construct a separate recovery file.
    bool blank_target = filled(disk + r->target * BANK_BYTES, BANK_BYTES, 255);
    if (!r->pending && !blank_target)
        goto done;
    uint8_t *other = disk + (1 - r->target) * BANK_BYTES;
    if (!diamond_block_valid(other, DIAMOND_GENERAL, 0) || diamond_word(other + DIAMOND_GENERAL - DIAMOND_FOOTER + 4) != r->disk.sequence)
        goto done;
    memcpy(disk + r->target * BANK_BYTES, ram, BANK_BYTES);
    bool has_storage = false;
    for (unsigned i = 0; i < 2; i++) {
        const uint8_t *box = disk + i * BANK_BYTES + DIAMOND_GENERAL;
        if (filled(box, DIAMOND_STORAGE, 255))
            continue;
        if (!diamond_block_valid(box, DIAMOND_STORAGE, 1) || diamond_word(box + DIAMOND_STORAGE - DIAMOND_FOOTER) != r->ram.generation)
            goto done;
        has_storage = true;
    }
    if (!has_storage)
        goto done;
    if (!absent(folder, "EXPORT.SAV")) {
        r->exported =
            load(folder, "EXPORT.SAV", tmp, BANK_SAVE_BYTES) && !memcmp(tmp, disk, BANK_SAVE_BYTES);
        if (!r->exported)
            r->state = REVIEW_CONFLICT;
        goto done;
    }
    if (!blank_target)
        goto done;
    r->eligible = true;
    return disk;
done:
    free(disk);
    return NULL;
}
