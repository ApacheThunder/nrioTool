#include "bank-setup.h"
#include "udisk/updater.h"
#include <string.h>
#include <stdio.h>
#ifdef ARM9
#include <nds.h>
#else
typedef uint32_t u32;
typedef uint8_t u8;
#endif
#include "../../../XuluMenu/arm9/nrio-driver/card/nand_ecc.h"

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

typedef struct {
    _Alignas(4) uint8_t data[BANK_PAGE], spare[64];
} raw_page;
_Static_assert(sizeof(raw_page) == SETUP_PAGE, "unexpected padding");
// A failed validation stays failed, even if the follow-up reads agree.
// Reuse the two bank buffers. Do not export any save data or arm a writer.
static void diagnose(const struct bank_device *d, struct bank_job *j, unsigned bank)
{
    raw_page *a = (raw_page *)j->work, *b = (raw_page *)(j->work + BANK_BYTES);
    const uint32_t base = j->plan.pair.addr[bank];
    char reason[48] = {0};
    unsigned first = 0, bad = 0, empty = 0;
    for (unsigned i = 0; i < BANK_BYTES / BANK_PAGE; ++i) {
        uint32_t at = base + i * BANK_PAGE;
        if (!d->read(at, a->data, a->spare) || !d->read(at, b->data, b->spare)) {
            snprintf(j->review, sizeof j->review, "Bank %u page %u\nRead failed at %08lX",
                     bank + 1, i, (unsigned long)at);
            return;
        }
        if (memcmp(a, b, sizeof *a)) {
            snprintf(j->review, sizeof j->review, "Bank %u page %u\n%s reads differ",
                     bank + 1, i, memcmp(a->data, b->data, BANK_PAGE) ? "Data" : "Spare");
            return;
        }
        const uint8_t *s = a->spare;
        if (blank(s, 64) && blank(a->data, BANK_PAGE)) {
            ++empty;
            continue;
        }
        if (memcmp(s, "\x55\xaa\x55\xaa", 4) || s[7] || s[11] || s[15]) {
            if (bad++ == 0) {
                first = i;
                snprintf(reason, sizeof reason, "Spare %02X%02X%02X%02X %02X%02X%02X",
                         s[0],s[1],s[2],s[3],s[7],s[11],s[15]);
            }
            continue;
        }
        for (unsigned k = 0; k < 4; ++k) {
            uint8_t ecc[3];
            nrio_calculate_sector_ecc((const uint32_t *)(a->data + k * 512), ecc);
            unsigned matches = 0;
            for (unsigned copy = 4; copy <= 12; copy += 4)
                matches += !memcmp(s + k * 16 + copy, ecc, 3);
            if (matches != 3) {
                if (bad++ == 0) {
                    first = i;
                    snprintf(reason, sizeof reason, "Sector %u ECC copies OK %u/3", k, matches);
                }
                break;
            }
        }
    }
    if (bad)
        snprintf(j->review, sizeof j->review,
                 "Bank %u first bad page %u\n%s\n%u failed, %u erased\nRepeat reads match",
                 bank + 1, first, reason, bad, empty);
    else if (empty && empty != BANK_BYTES / BANK_PAGE)
        snprintf(j->review, sizeof j->review, "Bank %u mixed pages\n%u erased, %u data\nRepeat reads match",
                 bank + 1, empty, BANK_BYTES / BANK_PAGE - empty);
    else
        snprintf(j->review, sizeof j->review, "Bank %u failed earlier\nRepeat reads now agree", bank + 1);
}

static bool check_pair(const struct bank_device *d, const struct bank_pair *p,
                       enum bank_state state[2], uint8_t *work, struct bank_job *review)
{
    if (!bank_geometry_ok(d) || !bank_layout(d, p) || !work)
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        state[i] = bank_read(d, p, i, work);
        if (state[i] == BANK_INVALID || bank_read(d, p, i, work + BANK_BYTES) != state[i] ||
            memcmp(work, work + BANK_BYTES, BANK_BYTES)) {
            if (review) diagnose(d, review, i);
            return false;
        }
    }
    if (state[0] == BANK_DATA || state[1] == BANK_DATA) return true;
    // An idle, registered pair can be blank after a format. No damaged
    // half exists to relocate. Only the read-only review accepts this.
    return review != NULL;
}

bool bank_pair_check(const struct bank_device *d, const struct bank_pair *p,
                     enum bank_state state[2], uint8_t *work)
{
    return check_pair(d, p, state, work, NULL);
}

bool bank_review_registered(const struct bank_device *d, struct bank_job *j)
{
    return check_pair(d, &j->plan.pair, j->states, j->work, j);
}

static bool table_read(const struct bank_device *d, raw_page *p)
{
    const uint8_t *s = p->spare;
    return d->read(d->table, p->data, p->spare) && !blank(p->data, BANK_PAGE) &&
           (s[0] == 0x55 || s[2] == 0x55) && (s[1] == 0xaa || s[3] == 0xaa) &&
           (s[7] == 0xab) + (s[11] == 0xab) + (s[15] == 0xab) >= 2;
}

// A few old allocation pages outside the proposed pair show one
// intermittent data bit. Never synthesize bytes or accept a different
// page. Require two consecutive exact rereads of the saved page.
static bool retry_untouched(const struct bank_device *d, const struct bank_plan *legacy,
                            unsigned page, const uint8_t *saved, raw_page *read)
{
    unsigned slot=page/128;
    uint32_t base=BANK_FIRST+slot*BANK_BYTES;
    if (!legacy || base==legacy->pair.addr[0] || base==legacy->pair.addr[1])
        return false;
    const uint8_t *tag=saved+BANK_PAGE;
    if ((tag[0]!=4 && tag[0]!=0x84) || tag[2] || tag[3] || tag[4]!=slot+8 ||
        !blank(tag+20,44) || memcmp(tag,read->spare,64)) return false;
    for (unsigned i=5;i<20;i++) if (tag[i]) return false;
    unsigned pos=0;
    while (pos<BANK_PAGE && saved[pos]==read->data[pos]) pos++;
    if (pos==BANK_PAGE) return false;
    unsigned bit=saved[pos]^read->data[pos];
    if ((bit&(bit-1)) || memcmp(saved+pos+1,read->data+pos+1,BANK_PAGE-pos-1))
        return false;
    unsigned consecutive=0;
    for (unsigned i=0;i<12;i++) {
        if (!d->read(BANK_FIRST+page*BANK_PAGE,read->data,read->spare)) return false;
        if (!memcmp(saved,read,SETUP_PAGE)) {
            if (++consecutive==2) return true;
        } else {
            if ((saved[pos]^read->data[pos])!=bit || memcmp(saved,read,pos) ||
                memcmp(saved+pos+1,(uint8_t *)read+pos+1,SETUP_PAGE-pos-1)) return false;
            consecutive=0;
        }
    }
    return false;
}

// A successful driver mount already validated every filesystem block mapping.
// Bracket the reserved-window scan with independent reads of the live table.
static bool scan_window(const struct bank_device *d, uint8_t *image, bool compare,
                        bank_progress_fn progress, const struct bank_plan *legacy)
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
            if (memcmp(saved, &check, sizeof check) && !retry_untouched(d,legacy,page,saved,&check))
                return false;
        } else
            memcpy(saved, &check, sizeof check);
    }
    return table_read(d, &check) && !memcmp(&marker, &check, sizeof check);
}

bool bank_capture_region(const struct bank_device *d, uint8_t *image, bool compare,
                         bank_progress_fn progress)
{
    return scan_window(d,image,compare,progress,NULL);
}

bool bank_compare_setup(const struct bank_device *d, uint8_t *image, bank_progress_fn progress)
{
#if !defined(NRIO_BANK_INSPECT_ONLY) && (!defined(NRIO_BANK_REPLACE) || defined(NRIO_BANK_SETUP))
    struct bank_plan legacy;
    if (bank_plan_legacy(d,image,&legacy))
        return scan_window(d,image,true,progress,&legacy);
#endif
    return scan_window(d,image,true,progress,NULL);
}

bool bank_plan_empty(const struct bank_device *d, const uint8_t *image, struct bank_plan *p, uint32_t *possible_save)
{
    if (possible_save) *possible_save = 0;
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
                    (!s[7] || !s[11] || !s[15])) {
                    if (possible_save) *possible_save = BANK_FIRST + i * BANK_BYTES;
                    return false;
                }
            }
            continue;
        }
        if (p->blank < 2)
            p->pair.addr[p->blank] = BANK_FIRST + i * BANK_BYTES;
        ++p->blank;
    }
    return p->blank >= 2 && bank_layout(d, &p->pair);
}

#if !defined(NRIO_BANK_INSPECT_ONLY) && (!defined(NRIO_BANK_REPLACE) || defined(NRIO_BANK_SETUP))
// Some legacy filesystems left zero-filled allocation blocks in the
// reserved window. Only consider uniform old tags, never directory pages,
// mixed blocks, modern bank records or data-bearing areas. Even a few
// isolated set bits require an explicit replacement review and backup.
static bool legacy_zero_area(const uint8_t *area, unsigned slot)
{
    const uint8_t *tag = area + BANK_PAGE;
    if ((tag[0] != 4 && tag[0] != 0x84) || tag[2] || tag[3] || tag[4] != 8 + slot ||
        !blank(tag + 20, 44)) return false;
    for (unsigned i=5; i<20; ++i) if (tag[i]) return false;
    unsigned bits=0;
    for (unsigned i=0; i<128; ++i, area+=SETUP_PAGE) {
        if (memcmp(area+BANK_PAGE,tag,64)) return false;
        for (unsigned k=0; k<BANK_PAGE; ++k)
            for (unsigned v=area[k]; v; v&=v-1)
                if (++bits>2) return false;
    }
    return true;
}

bool bank_plan_legacy(const struct bank_device *d, const uint8_t *image, struct bank_plan *plan)
{
    uint32_t possible;
    if (!image || !plan || !bank_geometry_ok(d) || d->pages!=128 ||
        bank_plan_empty(d,image,plan,&possible) || possible || plan->blank) return false;
    for (unsigned i=0; i<8 && plan->blank<2; ++i)
        if (legacy_zero_area(image+i*SETUP_BANK,i))
            plan->pair.addr[plan->blank++]=BANK_FIRST+i*BANK_BYTES;
    return plan->blank==2 && bank_layout(d,&plan->pair);
}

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

static bool check_source(const struct bank_device *d, uint32_t base, const uint8_t *image)
{
    if (!image) return check_blank(d,base);
    unsigned slot=(base-BANK_FIRST)/BANK_BYTES;
    const uint8_t *area=image+slot*SETUP_BANK;
    static raw_page page;
    if (!legacy_zero_area(area,slot)) return false;
    for (unsigned i=0; i<128; ++i)
        if (!d->read(base+i*BANK_PAGE,page.data,page.spare) ||
            memcmp(&page,area+i*SETUP_PAGE,SETUP_PAGE)) return false;
    return true;
}

bool bank_qualify_empty(const struct bank_device *d, const struct bank_plan *p,
                        const uint8_t *pattern, uint8_t *work, bank_progress_fn progress, const uint8_t *legacy)
{
    static raw_page desired, actual;
    if (!p || !pattern || !work || !bank_geometry_ok(d) || !d->erase || !d->program ||
        p->table != d->table || p->data_base != d->data_base || p->blank < 2 ||
        !bank_layout(d, &p->pair))
        return false;
    for (unsigned i = 0; i < 2; i++)
        if (!check_source(d, p->pair.addr[i],legacy))
            return false;
    for (unsigned pass = 0; pass < 3; pass++)
        for (unsigned i = 0; i < 2; i++) {
            uint32_t base = p->pair.addr[i];
            if (progress)
                progress(pass == 0 ? "Pattern" : pass == 1 ? "Inverse" : "Seed ECC", i + 1);
            if (!pass && !check_source(d, base,legacy))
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
                        const uint8_t *image, bank_progress_fn progress, bool legacy)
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
                (memcmp(&actual, wanted, sizeof actual) &&
                 (!legacy || selected || !retry_untouched(d,plan,slot*128+j,wanted,&actual))))
                return false;
        }
    }
    return table_read(d, &actual) && !memcmp(&marker, &actual, sizeof actual);
}
#endif
