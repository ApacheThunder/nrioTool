#include "retail_boot.h"

static bool within(uint32_t address, uint32_t length, uint32_t start, uint32_t end)
{
    return address >= start && address < end && length <= end - address;
}

bool retail_boot_layout(const uint32_t header[128], uint32_t rom_bytes,
                        struct retail_segment result[2])
{
    if (!header || !result || rom_bytes < 512)
        return false;
    const unsigned unit_code = (header[4] >> 16) & 0xff;
    if (unit_code != 0 && unit_code != 2)
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        const uint32_t *h = header + 8 + i * 4;
        struct retail_segment s = {h[0], h[1], h[2], h[3]};
        if (!s.length || (s.destination & 3) ||
            !within(s.source, s.length, 0x200, rom_bytes) ||
            !(within(s.destination, s.length, 0x02000000, 0x023f4000) ||
              (i == 1 && within(s.destination, s.length, 0x037f8000, 0x0380ff00))) ||
            !within(s.entry & ~1u, 1, s.destination, s.destination + s.length))
            return false;
        result[i] = s;
    }
    return result[0].destination >= result[1].destination + result[1].length ||
           result[1].destination >= result[0].destination + result[0].length;
}
