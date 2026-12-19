#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef bool (*b7_read_page)(void *, uint32_t, uint32_t *, uint32_t *);
typedef int (*b7_ecc)(uint8_t *, const uint8_t *);

enum b7_result {
    B7_OK, B7_SOURCE_IO, B7_SOURCE_ECC, B7_NO_VOTE, B7_COPY_IO,
    B7_NO_MATCH, B7_COPY_ECC
};

static inline enum b7_result b7_match_copy(uint32_t *address, const uint32_t *copies,
                                  unsigned count, unsigned *used, const uint32_t *buf,
                                  b7_read_page read, b7_ecc check)
{
    uint32_t spare[16];
    static uint32_t candidate[512]; // Serialized ARM9 scan, outside the DTCM stack.
    enum b7_result failure = B7_NO_MATCH;
    for (unsigned k = 0; k < count; ++k) {
        unsigned i;
        for (i = 0; i < 8; ++i) {
            if (!read(NULL, copies[k] + 2048*i, candidate, spare)) return B7_COPY_IO;
            if (memcmp(candidate, buf + 512*i, sizeof(candidate))) break;
            unsigned j;
            for (j = 0; j < 4; ++j)
                if (check((uint8_t *)(candidate + 128*j), (const uint8_t *)(spare + 4*j)))
                    break;
            if (j != 4) {
                failure = B7_COPY_ECC;
                break;
            }
        }
        if (i != 8) continue;
        *address = copies[k];
        ++*used;
        return B7_OK;
    }
    return failure;
}

// The set of weak sectors can change when the FTL moves a block.
// Match each needed replacement by all 16 KiB of corrected content.
// Never publish a physical address that still needs software correction.
static inline enum b7_result b7_repair_chunk(uint32_t *address, const uint32_t *copies,
                                  unsigned count, unsigned *used, uint32_t *buf,
                                  b7_read_page read, b7_ecc check, unsigned *sector)
{
    uint32_t spare[16];
    unsigned first = 0;
    bool changed = false;
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t *page = buf + 512*i;
        *sector = i*4;
        if (!read(NULL, *address + 2048*i, page, spare)) return B7_SOURCE_IO;
        for (unsigned j = 0; j < 4; ++j) {
            int status = check((uint8_t *)(page + 128*j), (const uint8_t *)(spare + 4*j));
            if (status >= 3) {
                *sector = i*4+j;
                return status == 4 ? B7_NO_VOTE : B7_SOURCE_ECC;
            }
            if (status == 1) {
                if (!changed) first = i*4+j;
                changed = true;
            }
        }
    }
    if (!changed) return B7_OK;
    *sector = first;
    return b7_match_copy(address, copies, count, used, buf, read, check);
}
