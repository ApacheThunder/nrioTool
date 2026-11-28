#include "archive-safe-mode.h"
#include <stddef.h>

const char *nrio_archive_safe_mode(uint32_t arm9_crc)
{
    switch (arm9_crc) {
        case 0xdca3e6fc: return "early Fire Link";
        case 0x9207ea03: return "Fire Link 8G";
        case 0x08dd4499: return "Fire Link 16G";
        case 0x7aa1f862: return "ExpressCard";
        case 0x9fd001d3: return "MK5 GIGA";
        case 0x903b7b00: return "MK5 DX";
        default: return NULL;
    }
}
