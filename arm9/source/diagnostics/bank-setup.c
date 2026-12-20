#include "bank-setup.h"
#include "udisk/updater.h"
#include <string.h>

static bool blank(const uint8_t *p, size_t n)
{
    while (n--)
        if (*p++ != 255)
            return false;
    return true;
}

bool bank_geometry_ok(const struct bank_device *d)
{
    if (!d || !d->read || (d->pages != 64 && d->pages != 128))
        return false;
    // The last two MiB before the filesystem hold FTL metadata.
    return d->data_base == (d->pages << 17) && d->data_base - 0x200000 >= BANK_LIMIT &&
           d->table >= d->data_base - 0x100000 && d->table < d->data_base &&
           d->table % (d->pages * BANK_PAGE) == 0;
}

enum registration bank_registration(const struct bank_device *d, const uint8_t *db, size_t n,
                                    struct bank_pair *pair)
{
    *pair = (struct bank_pair){0};
    if (!bank_geometry_ok(d) || !db || !n || n % 8 || n > BANK_BYTES)
        return CONFLICT;
    struct bank_pair p = {{0, 0}, d->pages};
    unsigned found = 0;
    for (size_t pos = 0; pos < n; pos += 8) {
        uint32_t row[2];
        memcpy(row, db + pos, 8);
        unsigned i = row[0] - 0xfeefab01u;
        if (i > 1)
            continue;
        if (found & (1u << i))
            return CONFLICT;
        found |= 1u << i;
        p.addr[i] = row[1];
    }
    if (!found)
        return UNREGISTERED;
    if (found != 3 || !bank_layout(d, &p))
        return CONFLICT;
    *pair = p;
    return REGISTERED;
}

bool bank_pair_check(const struct bank_device *d, const struct bank_pair *p,
                     enum bank_state state[2], uint8_t *work)
{
    if (!bank_geometry_ok(d) || !bank_layout(d, p) || !work)
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        state[i] = bank_read(d, p, i, work);
        if (state[i] == BANK_INVALID || bank_read(d, p, i, work + BANK_BYTES) != state[i] ||
            memcmp(work, work + BANK_BYTES, BANK_BYTES))
            return false;
    }
    return state[0] == BANK_DATA || state[1] == BANK_DATA;
}

typedef struct {
    _Alignas(4) uint8_t data[BANK_PAGE], spare[64];
} raw_page;
_Static_assert(sizeof(raw_page) == SETUP_PAGE, "unexpected padding");
static bool table_read(const struct bank_device *d, raw_page *p)
{
    const uint8_t *s = p->spare;
    return d->read(d->table, p->data, p->spare) && !blank(p->data, BANK_PAGE) &&
           (s[0] == 0x55 || s[2] == 0x55) && (s[1] == 0xaa || s[3] == 0xaa) &&
           (s[7] == 0xab) + (s[11] == 0xab) + (s[15] == 0xab) >= 2;
}

// A successful driver mount already validated every filesystem block mapping.
// Bracket the reserved-window scan with independent reads of the live table.
bool bank_capture_region(const struct bank_device *d, uint8_t *image, bool compare,
                         bank_progress_fn progress)
{
    static raw_page marker, check;
    if (!image || !bank_geometry_ok(d) || !table_read(d, &marker))
        return false;
    for (unsigned page = 0; page < 8 * 128; page++) {
        if (progress && !(page % 128))
            progress(compare ? "Check window" : "Read window", page / 128 + 1);
        uint8_t *saved = image + page * SETUP_PAGE;
        if (!d->read(BANK_FIRST + page * BANK_PAGE, check.data, check.spare))
            return false;
        if (compare) {
            if (memcmp(saved, &check, sizeof check))
                return false;
        } else
            memcpy(saved, &check, sizeof check);
    }
    return table_read(d, &check) && !memcmp(&marker, &check, sizeof check);
}

bool bank_plan_empty(const struct bank_device *d, const uint8_t *image, struct bank_plan *p)
{
    if (!p || !image || !bank_geometry_ok(d))
        return false;
    *p = (struct bank_plan){.data_base = d->data_base, .table = d->table, .pair.pages = d->pages};
    for (unsigned i = 0; i < 8; i++) {
        const uint8_t *area = image + i * SETUP_BANK;
        if (!blank(area, SETUP_BANK)) {
            // An unregistered save-shaped or partly initialized bank needs
            // recovery. Don't allocate elsewhere and strand the original.
            for (unsigned j = 0; j < 128; j++) {
                const uint8_t *s = area + j * SETUP_PAGE + BANK_PAGE;
                if ((s[0] == 0x55 || s[2] == 0x55) && (s[1] == 0xaa || s[3] == 0xaa) &&
                    (!s[7] || !s[11] || !s[15]))
                    return false;
            }
            continue;
        }
        if (p->blank < 2)
            p->pair.addr[p->blank] = BANK_FIRST + i * BANK_BYTES;
        ++p->blank;
    }
    return p->blank >= 2 && bank_layout(d, &p->pair);
}

#ifndef NRIO_BANK_INSPECT_ONLY
static void seed(raw_page *p)
{
    memset(p, 255, sizeof *p);
    uint8_t *s = p->spare;
    s[0] = s[2] = 0x55;
    s[1] = s[3] = 0xaa;
    s[7] = s[11] = s[15] = 0;
    for (unsigned i = 0; i < 4; i++, s += 16) {
        udisk_payload_ecc(p->data + 512 * i, s + 8);
        memcpy(s + 4, s + 8, 3);
        memcpy(s + 12, s + 8, 3);
    }
}

static bool check_blank(const struct bank_device *d, uint32_t base)
{
    static raw_page page;
    for (unsigned off = 0; off < BANK_BYTES; off += BANK_PAGE)
        if (!d->read(base + off, page.data, page.spare) || !blank(page.data, BANK_PAGE) ||
            !blank(page.spare, 64))
            return false;
    return true;
}

bool bank_qualify_empty(const struct bank_device *d, const struct bank_plan *p,
                        const uint8_t *pattern, uint8_t *work, bank_progress_fn progress)
{
    static raw_page desired, actual;
    if (!p || !pattern || !work || !bank_geometry_ok(d) || !d->erase || !d->program ||
        p->table != d->table || p->data_base != d->data_base || p->blank < 2 ||
        !bank_layout(d, &p->pair))
        return false;
    for (unsigned i = 0; i < 2; i++)
        if (!check_blank(d, p->pair.addr[i]))
            return false;
    for (unsigned pass = 0; pass < 3; pass++)
        for (unsigned i = 0; i < 2; i++) {
            uint32_t base = p->pair.addr[i];
            if (progress)
                progress(pass == 0 ? "Pattern" : pass == 1 ? "Inverse" : "Seed ECC", i + 1);
            if (!pass && !check_blank(d, base))
                return false;
            for (unsigned off = 0; off < BANK_BYTES; off += d->pages * BANK_PAGE)
                if (!d->erase(base + off))
                    return false;
            if (!check_blank(d, base))
                return false;
            if (pass == 2)
                seed(&desired);
            for (unsigned check = 0; check < 2; check++)
                for (unsigned off = 0; off < BANK_BYTES; off += BANK_PAGE) {
                    if (pass != 2) {
                        for (unsigned k = 0; k < BANK_PAGE; k++)
                            desired.data[k] = pattern[off + k] ^ (pass ? 255 : 0);
                        memcpy(desired.spare, desired.data, 64);
                    }
                    if (!check) {
                        if (!d->program(base + off, desired.data, desired.spare))
                            return false;
                    } else if (!d->read(base + off, actual.data, actual.spare) ||
                               memcmp(&desired, &actual, sizeof actual))
                        return false;
                }
        }
    enum bank_state states[2];
    return bank_pair_check(d, &p->pair, states, work) && states[0] == BANK_DATA &&
           states[1] == BANK_DATA && blank(work, BANK_SAVE_BYTES);
}

bool bank_verify_region(const struct bank_device *d, const struct bank_plan *plan,
                        const uint8_t *image, bank_progress_fn progress)
{
    static raw_page expected, actual, marker;
    if (!bank_geometry_ok(d) || !bank_layout(d, &plan->pair) || !table_read(d, &marker))
        return false;
    seed(&expected);
    for (unsigned slot = 0; slot < 8; slot++) {
        if (progress)
            progress("Final check", slot + 1);
        uint32_t base = BANK_FIRST + slot * BANK_BYTES;
        bool selected = plan->pair.addr[0] == base || plan->pair.addr[1] == base;
        for (unsigned j = 0; j < 128; j++) {
            const void *wanted =
                selected ? (const void *)&expected : image + slot * SETUP_BANK + j * SETUP_PAGE;
            if (!d->read(base + j * BANK_PAGE, actual.data, actual.spare) ||
                memcmp(&actual, wanted, sizeof actual))
                return false;
        }
    }
    return table_read(d, &actual) && !memcmp(&marker, &actual, sizeof actual);
}
#endif
