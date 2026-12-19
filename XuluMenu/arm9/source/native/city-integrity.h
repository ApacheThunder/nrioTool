#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// Observed on the YC2P Freeplay profile and both city slots. End is
// exclusive. These checks do not cover Challenge progress in the tail.
static inline bool city_sum(const uint8_t *data, unsigned at, unsigned end)
{
    uint32_t sum = 0, saved, high;
    memcpy(&saved, data + at, 4);
    memcpy(&high, data + at + 4, 4);
    for (unsigned i = at + 8; i < end; ++i) sum += data[i];
    return !high && saved == sum;
}

static inline bool city_valid(const uint8_t *data)
{
    return !memcmp(data, "SimCity", 8) && city_sum(data, 8, 0x3480) &&
        (!(data[16] & 2) || city_sum(data, 0x3480, 0x37df4)) &&
        (!(data[16] & 4) || city_sum(data, 0x37df4, 0x6c768));
}
