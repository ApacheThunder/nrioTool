#include "retail-header.h"

#include <nds.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

static bool alnumASCII(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

enum XuluNdsKind xuluNdsKind(const char *path)
{
    size_t len = strlen(path);
    if (len < 4 || strcasecmp(path + len - 4, ".nds")) return XULU_NDS_HOMEBREW;

    uint8_t header[0x160] __attribute__((aligned(4)));
    FILE *file = fopen(path, "rb");
    if (!file) return XULU_NDS_HOMEBREW;
    bool complete = fread(header, 1, sizeof(header), file) == sizeof(header);
    fclose(file);

    if (!complete || (header[0x12] != 0 && header[0x12] != 2 && header[0x12] != 3))
        return XULU_NDS_HOMEBREW;

    // GodMode9Nrio has a retail-looking ID and a TWL header, but has
    // ordinary DS-mode binaries. Keep it on the DLDI homebrew path.
    if ((!memcmp(header, "GODMODE9N", 9) && !memcmp(header + 0x0c, "HGMN", 4)) ||
        !memcmp(header + 0x0c, "PASS", 4) || !memcmp(header + 0x10, "00", 2))
        return XULU_NDS_HOMEBREW;
    for (unsigned i = 0x0c; i < 0x12; ++i)
        if (!alnumASCII(header[i])) return XULU_NDS_HOMEBREW;
    if (swiCRC16(0xffff, header + 0xc0, 0x9c) != 0xcf56 ||
        swiCRC16(0xffff, header, 0x15e) != (header[0x15e] | header[0x15f] << 8))
        return XULU_NDS_HOMEBREW;
    if (header[0x12] == 3) return XULU_NDS_TWL_ONLY;
    return header[0x12] == 2 ? XULU_NDS_TWL_ENHANCED : XULU_NDS_RETAIL;
}
