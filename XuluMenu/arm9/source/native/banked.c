#include "launch-spinner.h"
#include "banked.h"
#include <stdio.h>
#include <string.h>
#ifdef ARM9
#include <nds.h>
#else
typedef uint32_t u32;
typedef uint8_t u8;
#endif
#include "../../nrio-driver/card/nand_ecc.h"

bool bank_layout(const struct bank_device *d, const struct bank_pair *p)
{
    if (!p || !d || (d->pages != 64 && d->pages != 128) || p->pages != d->pages ||
        d->data_base < BANK_LIMIT || d->table < BANK_LIMIT || d->table >= d->data_base ||
        p->addr[0] == p->addr[1])
        return false;
    for (unsigned i = 0; i < 2; i++)
        if (p->addr[i] < BANK_FIRST || p->addr[i] >= BANK_LIMIT || (p->addr[i] & (BANK_BYTES - 1)))
            return false;
    return true;
}

bool bank_lookup(const struct bank_device *d, struct bank_pair *p)
{
    FILE *f = fopen(XULU_BANK_ROOT "savetype.sdb", "rb");
    if (!f)
        return false;
    *p = (struct bank_pair){{0, 0}, d->pages};
    uint32_t row[2];
    size_t n;
    bool ok = true;
    while ((n = fread(row, 1, sizeof(row), f)) == sizeof(row)) {
        unsigned i = row[0] - 0xfeefab01u;
        if (i > 1)
            continue;
        if (p->addr[i] || !row[1]) {
            ok = false;
            break;
        }
        p->addr[i] = row[1];
    }
    ok = ok && !n && !ferror(f);
    return fclose(f) == 0 && ok && bank_layout(d, p);
}

static bool erased(const uint8_t *p, size_t n)
{
    while (n--)
        if (*p++ != 0xff)
            return false;
    return true;
}

static void metadata(uint8_t *s, const uint8_t *page)
{
    memset(s, 0xff, 64);
    s[0] = s[2] = 0x55;
    s[1] = s[3] = 0xaa;
    s[7] = s[11] = s[15] = 0;
    for (unsigned i = 0; i < 4; i++, s += 16) {
        nrio_calculate_sector_ecc((const uint32_t *)page + 128 * i, s + 8);
        memcpy(s + 4, s + 8, 3);
        memcpy(s + 12, s + 8, 3);
    }
}

enum bank_state bank_read(const struct bank_device *d, const struct bank_pair *p, unsigned index,
                          uint8_t *data)
{
    if (!bank_layout(d, p) || index > 1 || !data || !d->read)
        return BANK_INVALID;
    enum bank_state state = BANK_INVALID;
    for (unsigned off = 0; off < BANK_BYTES; off += BANK_PAGE) {
        uint8_t s[64] __attribute__((aligned(4)));
        uint8_t *page = data + off;
        if (!d->read(p->addr[index] + off, page, s))
            return BANK_INVALID;
        enum bank_state cur = BANK_ERASED;
        if (!erased(s, 64) || !erased(page, BANK_PAGE)) {
            uint8_t expected[64];
            metadata(expected, page);
            if (memcmp(s, expected, 4) || s[7] || s[11] || s[15])
                return BANK_INVALID;
            for (unsigned i = 0; i < 64; i += 16)
                for (unsigned j = 4; j <= 12; j += 4)
                    if (memcmp(s + i + j, expected + i + j, 3))
                        return BANK_INVALID;
            cur = BANK_DATA;
        }
        if (off && state != cur)
            return BANK_INVALID;
        state = cur;
        XULU_PROGRESS();
    }
    return state;
}

#ifndef XULU_BRIDGE
// Existing banks only. After a strict failure, require two identical raw
// reads of every page. Never substitute a corrected byte or infer an
// erased bank. Program and erase verification still use bank_read.
enum bank_state bank_read_save(const struct bank_device *d, const struct bank_pair *p,
                               unsigned index, uint8_t *data)
{
    enum bank_state state = bank_read(d, p, index, data);
    if (state != BANK_INVALID || !bank_layout(d, p) || index > 1 || !data || !d->read)
        return state;

    // Synchronous menu only. Keep the extra page off the ARM9 stack.
    static uint8_t again[BANK_PAGE] __attribute__((aligned(4)));
    for (unsigned off = 0; off < BANK_BYTES; off += BANK_PAGE) {
        uint8_t spare[64] __attribute__((aligned(4))), repeat[64] __attribute__((aligned(4)));
        uint8_t *page = data + off;
        uint32_t at = p->addr[index] + off;
        if (!d->read(at, page, spare) || !d->read(at, again, repeat) ||
            memcmp(page, again, BANK_PAGE) || memcmp(spare, repeat, 64))
            return BANK_INVALID;
        uint8_t expected[64];
        metadata(expected, page);
        if (memcmp(spare, expected, 4) || spare[7] || spare[11] || spare[15])
            return BANK_INVALID;
        for (unsigned i = 0; i < 64; i += 16) {
            unsigned matches = 0;
            for (unsigned j = 4; j <= 12; j += 4)
                matches += !memcmp(spare + i + j, expected + i + j, 3);
            if (matches < 2)
                return BANK_INVALID;
        }
        XULU_PROGRESS();
    }
    return BANK_DATA;
}
#endif

// Never allocate by probing NAND. Only reuse a verified stock pair.
// Check both sides before changing either. A pending owner must be
// committed by the caller before reaching this routine.
bool bank_restore(const struct bank_device *d, const struct bank_pair *p, const uint8_t *save,
                  uint8_t *verify)
{
    if (!bank_layout(d, p) || !d->erase || !d->program || !save || !verify)
        return false;
    enum bank_state states[2];
    for (unsigned i = 0; i < 2; i++) {
        states[i] = bank_read_save(d, p, i, verify + i * BANK_BYTES);
        if (states[i] == BANK_INVALID)
            return false;
    }
    // A restored SAVETYPE.SDB can name two never-programmed banks.
    // Recheck every data and spare byte before programming without erase.
    if (states[0] == BANK_ERASED && states[1] == BANK_ERASED) {
        for (unsigned i = 0; i < 2; ++i)
            if (bank_read(d, p, i, verify + i * BANK_BYTES) != BANK_ERASED)
                return false;
    }
    for (unsigned i = 0; i < 2; i++) {
        const uint8_t *src = save + i * BANK_BYTES;
        uint8_t *check = verify + i * BANK_BYTES;
        if (states[i] == BANK_DATA && !memcmp(src, check, BANK_BYTES))
            continue;
        if (states[i] == BANK_DATA) {
            for (unsigned j = 0; j < BANK_BYTES; j += d->pages * BANK_PAGE)
                if (!d->erase(p->addr[i] + j))
                    return false;
            if (bank_read(d, p, i, check) != BANK_ERASED)
                return false;
        }
        for (unsigned off = 0; off < BANK_BYTES; off += BANK_PAGE) {
            uint8_t s[64] __attribute__((aligned(4)));
            metadata(s, src + off);
            if (!d->program(p->addr[i] + off, src + off, s))
                return false;
            XULU_PROGRESS();
        }
        if (bank_read(d, p, i, check) != BANK_DATA || memcmp(src, check, BANK_BYTES))
            return false;
    }
    return true;
}

bool bank_overlay_map(uint32_t *rom, unsigned count, uint32_t offset, const uint32_t *overlay,
                      unsigned overlay_count, unsigned mask)
{
    const unsigned first = offset / BANK_CHUNK;
    if (!rom || !overlay || !first || offset % BANK_CHUNK || first > count || count - first < 15 ||
        overlay_count != 16 || !(mask & 1) || mask > 0xffff)
        return false;
    rom[0] = overlay[0];
    for (unsigned i = 1; i < 16; ++i)
        if (mask & (1u << i)) rom[first+i-1] = overlay[i];
    return true;
}
