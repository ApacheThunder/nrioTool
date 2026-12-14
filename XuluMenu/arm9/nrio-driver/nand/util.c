#include "../nrio.h"
#include "page.h"
u8 nrio_count_bits(u32 value)
{
    u8 count = 0;

    while (value != 0) {
        if (value & 1) {
            ++count;
        }
        value >>= 1;
    }
    return count;
}
