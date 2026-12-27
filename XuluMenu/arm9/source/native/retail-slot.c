#include "retail-slot.h"
#include "retail-map.h"
#include "rom-map.h"

#include <string.h>

_Static_assert(XULU_RETAIL_TABLE_BYTES == 0x10000,
               "Retail map must fit the stock address table");

static bool valid_map_address(uint32_t word, uint32_t data_base, uint64_t nand_end)
{
    return word >= data_base && !(word & (NRIO_LAUNCH_CHUNK - 1)) &&
           (uint64_t)word + NRIO_LAUNCH_CHUNK <= nand_end;
}

enum { WORDS = XULU_MAP_PAGE_BYTES / 4, SPARE = XULU_MAP_PAGE_SPARE / 4 };

static bool erased(const uint32_t *words, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (words[i] != UINT32_MAX) return false;
    return true;
}

// Stock writes stack bytes to the spare area of programmed map pages.
// Reclaim a marked block only when the entire block has the stock map
// layout. This also checks the adjacent slot on 256 KiB erase blocks.
static enum xulu_slot_result check_old_map_block(const struct xulu_slot_io *io,
    uint32_t block, uint32_t erase_bytes, uint32_t data_base, uint64_t nand_end,
    uint32_t actual[WORDS], uint32_t spare[SPARE])
{
    for (uint32_t slot = block; slot < block + erase_bytes; slot += XULU_RETAIL_SLOT_STEP) {
        bool ended = false;
        for (uint32_t offset = 0; offset < XULU_RETAIL_SLOT_STEP; offset += XULU_MAP_PAGE_BYTES) {
            if (!io->read(io->context, slot + offset, actual, spare))
                return XULU_SLOT_SCAN_READ;
            if (erased(actual, WORDS)) {
                if (!erased(spare, SPARE)) return XULU_SLOT_BAD_BLOCK;
                ended = true;
                continue;
            }
            // A lone bad-block byte is still a marker, even on a map page.
            if ((spare[0] | 255u) == UINT32_MAX && (spare[0] & 255u) != 255u &&
                erased(spare + 1, SPARE - 1))
                return XULU_SLOT_BAD_BLOCK;
            if (ended || offset >= XULU_RETAIL_TABLE_BYTES ||
                !valid_map_address(actual[0], data_base, nand_end))
                return XULU_SLOT_UNKNOWN_CONTENT;
            for (unsigned i = 1; i < WORDS; ++i) {
                if (actual[i] == 0) ended = true;
                else if (ended || !valid_map_address(actual[i], data_base, nand_end))
                    return XULU_SLOT_UNKNOWN_CONTENT;
            }
        }
    }
    return XULU_SLOT_OK;
}

// Compare all page-rounded words including the required zero padding.
// A mismatch may stop early, but reuse requires every word to match.
static bool matches_page(const uint32_t *actual, const uint32_t *map,
                         uint32_t count, uint32_t page)
{
    for (uint32_t word = 0; word < WORDS; ++word) {
        uint32_t i = page * WORDS + word;
        if (actual[word] != (i < count ? map[i] : 0)) return false;
    }
    return true;
}

enum xulu_slot_result xulu_find_stock_slot(const struct xulu_slot_io *io,
    uint32_t erase_bytes, uint32_t data_base, uint64_t nand_end,
    const uint32_t *map, uint32_t count, uint32_t *preferred, bool *matched)
{
    if (!preferred || !matched) return XULU_SLOT_INVALID;
    *preferred = 0;
    *matched = false;
    if (!io || !io->read || !map || !count || count > XULU_RETAIL_TABLE_BYTES / sizeof(uint32_t) ||
        (erase_bytes != 0x20000 && erase_bytes != 0x40000) ||
        data_base < XULU_RETAIL_END_SLOTS || nand_end <= data_base)
        return XULU_SLOT_INVALID;
    for (uint32_t i = 0; i < count; ++i)
        if (!valid_map_address(map[i], data_base, nand_end)) return XULU_SLOT_INVALID;

    static uint32_t data[WORDS], spare[SPARE];
    const uint32_t pages = (count + WORDS - 1) / WORDS;
    unsigned candidates = 0;
    for (uint32_t slot = XULU_RETAIL_FIRST_SLOT; slot < XULU_RETAIL_END_SLOTS;
         slot += XULU_RETAIL_SLOT_STEP) {
        uint32_t page = 0;
        for (; page < pages; ++page) {
            if (!io->read(io->context, slot + page * XULU_MAP_PAGE_BYTES, data, spare))
                return XULU_SLOT_SCAN_READ;
            if (!matches_page(data, map, count, page)) break;
        }
        if (page == pages) {
            *matched = true;
            *preferred = slot;
            return XULU_SLOT_OK;
        }
        if (!page && !(slot % erase_bytes) && erased(data, WORDS) && erased(spare, SPARE))
            candidates |= 1u << ((slot - XULU_RETAIL_FIRST_SLOT) / erase_bytes);
    }

    // A 256 KiB erase takes out two slots. Check the whole block including
    // spare data before preferring an unused one over a populated slot.
    for (uint32_t block = XULU_RETAIL_FIRST_SLOT; candidates; block += erase_bytes, candidates >>= 1) {
        if (!(candidates & 1)) continue;
        uint32_t at = XULU_MAP_PAGE_BYTES;
        for (; at < erase_bytes; at += XULU_MAP_PAGE_BYTES) {
            if (!io->read(io->context, block + at, data, spare)) return XULU_SLOT_SCAN_READ;
            if (!erased(data, WORDS) || !erased(spare, SPARE)) break;
        }
        if (at == erase_bytes) {
            *preferred = block;
            break;
        }
    }
    return XULU_SLOT_OK;
}

enum xulu_slot_result xulu_publish_stock_slot(const struct xulu_slot_io *io,
    uint32_t slot, uint32_t erase_bytes, uint32_t data_base, uint64_t nand_end,
    const uint32_t *map, uint32_t count)
{
    if (!io || !io->read || !io->program || !io->erase || !map ||
        !count || count > XULU_RETAIL_TABLE_BYTES / sizeof(uint32_t) ||
        (erase_bytes != 0x20000 && erase_bytes != 0x40000) ||
        slot < XULU_RETAIL_FIRST_SLOT || slot >= XULU_RETAIL_END_SLOTS ||
        (slot - XULU_RETAIL_FIRST_SLOT) % XULU_RETAIL_SLOT_STEP ||
        data_base < XULU_RETAIL_END_SLOTS || nand_end <= data_base)
        return XULU_SLOT_INVALID;
    for (uint32_t i = 0; i < count; ++i)
        if (!valid_map_address(map[i], data_base, nand_end)) return XULU_SLOT_INVALID;

    static uint32_t actual[WORDS], expected[WORDS], spare[SPARE];
    const uint32_t pages = (count + WORDS - 1) / WORDS;
    // Stock 2.56 compares the rounded map length before it considers the
    // next slot. The rest of the slot and spare bytes aren't map entries.
    for (unsigned pass = 0; pass < 2; ++pass) {
        bool matches = true;
        for (uint32_t page = 0; page < pages; ++page) {
            if (!io->read(io->context, slot + page * XULU_MAP_PAGE_BYTES, actual, spare))
                return pass ? XULU_SLOT_VERIFY_READ : XULU_SLOT_SCAN_READ;
            if (!matches_page(actual, map, count, page)) matches = false;
        }
        if (matches) return XULU_SLOT_OK;
        if (pass) return XULU_SLOT_VERIFY_MISMATCH;

        const uint32_t block = slot & ~(erase_bytes - 1);
        bool reclaim = false;
        for (unsigned i = 0; i < 2; ++i) {
            if (!io->read(io->context, block + i * XULU_MAP_PAGE_BYTES, actual, spare))
                return XULU_SLOT_SCAN_READ;
            if ((spare[0] & 255u) == 255u) continue;
            const enum xulu_slot_result status = check_old_map_block(io, block, erase_bytes,
                data_base, nand_end, actual, spare);
            if (status != XULU_SLOT_OK) return status;
            reclaim = true;
            break;
        }
        if (!io->erase(io->context, slot)) return XULU_SLOT_ERASE_COMMAND;
        const uint32_t first = reclaim ? block : slot;
        const uint32_t bytes = reclaim ? erase_bytes : pages * XULU_MAP_PAGE_BYTES;
        for (uint32_t at = first; at < first + bytes; at += XULU_MAP_PAGE_BYTES) {
            if (!io->read(io->context, at, actual, spare)) return XULU_SLOT_ERASE_READ;
            if (!erased(actual, WORDS) || !erased(spare, SPARE))
                return XULU_SLOT_ERASE_NOT_BLANK;
        }
        for (uint32_t page = 0; page < pages; ++page) {
            uint32_t left = count - page * WORDS;
            if (left > WORDS) left = WORDS;
            memset(expected, 0, sizeof(expected));
            memcpy(expected, map + page * WORDS, left * sizeof(*map));
            if (!io->program(io->context, slot + page * XULU_MAP_PAGE_BYTES, expected))
                return XULU_SLOT_PROGRAM;
        }
    }
    return XULU_SLOT_VERIFY_MISMATCH;
}

#include "../../../dual/pair.inc"
