#include "../bootloader/source/retail_boot.h"

// Check the actual published banks, including the upper bank's two relocated
// chunks. Capture every reference before opening the mapped read window.
static bool verify_dual_window(const uint32_t *map, uint32_t lower, uint32_t upper)
{
    static const unsigned indices[] = {2, 16383, 32766, 32767, 16386};
    static uint32_t expected[5][128], page[512];
    uint32_t spare[16], actual[128], reply;
    nrio_cached_logical_page = UINT32_MAX;
    for (unsigned i = 0; i < 5; ++i) {
        if (!read_slot_page(NULL, map[indices[i]], page, spare)) return false;
        memcpy(expected[i], page, sizeof(expected[i]));
    }
    // A -> B -> A. The normal launch sequence then configures the save device.
    for (unsigned pass = 0; pass < 3; ++pass) {
        const uint32_t slot = pass == 1 ? upper : lower;
        const uint32_t select[] = {0x07000000, 0x08000000 | slot, 0x09000000, 0x0fb40000};
        for (unsigned i = 0; i < 4; ++i)
            if (!retail_transfer(0xc1, select[i], 0xaf000000, &reply, 1)) return false;
        for (unsigned i = 0; i < 5; ++i) {
            if ((indices[i] >= 16384) != (pass == 1)) continue;
            uint32_t offset = (indices[i] % 16384) * NRIO_LAUNCH_CHUNK;
            if (!retail_transfer(0xb7, offset, XULU_B7_TIMING, actual, 128) ||
                memcmp(expected[i], actual, sizeof(actual))) return false;
        }
    }
    return true;
}
