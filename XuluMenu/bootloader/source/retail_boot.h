#ifndef XULU_RETAIL_BOOT_H
#define XULU_RETAIL_BOOT_H

#include <stdbool.h>
#include <stdint.h>

enum { XULU_B7_TIMING = 0xB11802FEu, XULU_BOOT_HEADER_BYTES = 0x170 };

struct retail_segment {
    uint32_t source, entry, destination, length;
};

/* Tested retail path is NTR. Keep the loader's stub/shared area outside
 * either image, and reject malformed headers before touching game RAM. */
bool retail_boot_layout(const uint32_t header[128], uint32_t rom_bytes,
                        struct retail_segment result[2]);

#endif
