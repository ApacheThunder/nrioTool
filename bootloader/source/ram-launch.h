#ifndef NRIO_RAM_LAUNCH_H
#define NRIO_RAM_LAUNCH_H

#include <stdbool.h>
#include <stdint.h>

// Staging is above both CPUs' main images and below the ARM7i load area.
#define NRIO_TWL_IMAGE UINT32_C(0x02600000)
// File installer and embed_bundle.py accept launchers up to 2 MiB.
// The staging interval [0x02600000, 0x02800000) ends before ARM7i at 0x02e80000.
#define NRIO_TWL_LIMIT UINT32_C(0x200000)

#define NRIO_RAM_IMAGE UINT32_C(0x02280000)
#define NRIO_RAM_IMAGE_LIMIT UINT32_C(0x40000)

static inline bool nrio_ram_segment_valid(uint32_t file_size, uint32_t offset, uint32_t length,
                                          uint32_t destination, uint32_t entry,
                                          uint32_t first, uint32_t limit)
{
    entry &= ~1u;
    return offset >= 0x200 && offset <= file_size && length && length <= file_size - offset &&
           !((offset | length | destination) & 3) && destination >= first && destination < limit &&
           length <= limit - destination && entry >= destination && entry - destination < length;
}

static inline bool nrio_ram_image_valid(const uint32_t *header, uint32_t length)
{
    if (length < 0x200 || length > NRIO_RAM_IMAGE_LIMIT || length & 3) return false;
    return nrio_ram_segment_valid(length, header[8], header[11], header[10], header[9],
                                 0x02000000, NRIO_RAM_IMAGE) &&
           (nrio_ram_segment_valid(length, header[12], header[15], header[14], header[13],
                                  0x037f8000, 0x03810000) ||
            nrio_ram_segment_valid(length, header[12], header[15], header[14], header[13],
                                  0x02380000, 0x023fc000));
}

// XUTW and XUFM use the same libnds CRT load addresses. The extended
// sections are relocated by the CRT and have no independent entry point.
static inline bool nrio_twl_layout_valid(const uint32_t *header, uint32_t length)
{
    if (length < 0x4000 || length > NRIO_TWL_LIMIT || (length & 3) ||
        header[0x210 / 4] != length)
        return false;
    static const uint32_t fields[] = {0x20/4, 0x30/4, 0x1c0/4, 0x1d0/4};
    static const uint32_t bases[] = {0x02000000, 0x02380000, 0x02400000, 0x02e80000};
    static const uint32_t limits[] = {0x022fd800, 0x023fc000, NRIO_TWL_IMAGE, 0x02ff0000};
    uint32_t end = 0x4000;
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t *seg = header + fields[i];
        if (seg[0] < end || seg[2] != bases[i] ||
            !nrio_ram_segment_valid(length, seg[0], seg[3], seg[2],
                                    i < 2 ? seg[1] : seg[2], bases[i], limits[i]))
            return false;
        end = seg[0] + seg[3];
    }
    return true;
}

// Only RAM launches use this tag in place of an SD file cluster.
#define NRIO_CART_MENU_TAG UINT32_C(0x4d465558)
static inline bool nrio_cart_menu_valid(const uint32_t *header, uint32_t length)
{
    return nrio_twl_layout_valid(header, length) && header[3] == NRIO_CART_MENU_TAG &&
           (header[4] & 0xffffff) == 0x023130;
}

static inline bool nrio_twl_image_valid(const uint32_t *header, uint32_t length)
{
    return nrio_twl_layout_valid(header, length) && header[3] == UINT32_C(0x57545558) &&
           ((header[4] >> 16) & 0xff) == 3;
}

#endif
