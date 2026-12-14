#ifndef XULU_NATIVE_RETAIL_PROFILE_H
#define XULU_NATIVE_RETAIL_PROFILE_H

#include <stdbool.h>
#include <stdint.h>

/* Stock N-Card save command pairs. Selector 4 shares selector 3's
 * hardware setting, but stock also patches software for 4 Mbit saves. */
static inline bool xulu_native_save_words(unsigned selector, uint32_t words[2])
{
    switch (selector) {
    case 1: words[0] = 0x0B600000; words[1] = 0x0C000000; return true;
    case 2: words[0] = 0x0B6B0000; words[1] = 0x0C200000; return true;
    case 3:
    case 4: words[0] = 0x0B740000; words[1] = 0x0C330000; return true;
    default: return false;
    }
}
#endif
