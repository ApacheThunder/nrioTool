#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Observed ADAE main-save blocks. The box data and general state rotate
// independently. Do not use the general slot to select the storage block.
enum { DIAMOND_GENERAL = 0xc100, DIAMOND_STORAGE = 0x121e0, DIAMOND_FOOTER = 20 };

static inline uint32_t diamond_word(const uint8_t *p)
{
    uint32_t n;
    memcpy(&n, p, sizeof n);
    return n;
}

static inline bool diamond_block_valid(const uint8_t *p, unsigned len, unsigned kind)
{
    const uint8_t *f = p + len - DIAMOND_FOOTER;
    if (diamond_word(f + 8) != len || diamond_word(f + 12) != 0x20060623 || f[16] != kind || f[17])
        return false;
    uint16_t crc = 0xffff;
    for (; p < f; ++p) {
        crc ^= (uint16_t)*p << 8;
        for (unsigned i = 0; i < 8; ++i)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc == (f[18] | (f[19] << 8));
}

struct diamond_slot {
    const uint8_t *data;
    uint32_t generation, sequence;
};

// Empty records are allowed. Every populated block must verify before it
// can participate in automatic replacement. Equal counters must agree.
static inline bool diamond_latest(const uint8_t *save, unsigned kind, struct diamond_slot *latest)
{
    unsigned len = kind ? DIAMOND_STORAGE : DIAMOND_GENERAL;
    latest->data = NULL;
    for (unsigned i = 0; i < 2; ++i) {
        const uint8_t *p = save + i * 0x40000 + (kind ? DIAMOND_GENERAL : 0);
        unsigned j = 0;
        while (j < len && p[j] == 255) ++j;
        if (j == len) continue;
        if (!diamond_block_valid(p, len, kind)) return false;
        const uint8_t *f = p + len - DIAMOND_FOOTER;
        uint32_t gen = diamond_word(f), seq = diamond_word(f + 4);
        if (gen == UINT32_MAX || seq == UINT32_MAX) return false;
        if (latest->data) {
            if (gen == latest->generation && seq == latest->sequence && memcmp(p, latest->data, len))
                return false;
            if (gen < latest->generation || (gen == latest->generation && seq <= latest->sequence))
                continue;
        }
        *latest = (struct diamond_slot){p, gen, seq};
    }
    return latest->data != NULL;
}

static inline bool diamond_valid(const uint8_t *save, struct diamond_slot slots[2])
{
    if (!diamond_latest(save, 0, slots) || !diamond_latest(save, 1, slots + 1)) return false;
    return slots[0].generation == slots[1].generation &&
           slots[0].data[0x88] < 60 && slots[0].data[0x89] < 60;
}

static inline bool diamond_advances(const struct diamond_slot next[2],
                                    const struct diamond_slot prior[2])
{
    // Play time is not a clock for ordering saves. Several saves can be
    // made in one minute. Refuse a trainer change or an ambiguous rollback.
    if (memcmp(next[0].data + 0x64, prior[0].data + 0x64, 20)) return false;
    for (unsigned i = 0; i < 2; ++i) {
        if (next[i].generation < prior[i].generation) return false;
        if (next[i].generation > prior[i].generation) continue;
        if (next[i].sequence < prior[i].sequence) return false;
        if (next[i].sequence == prior[i].sequence &&
            memcmp(next[i].data, prior[i].data, i ? DIAMOND_STORAGE : DIAMOND_GENERAL)) return false;
    }
    return true;
}
