#include "save-type.h"
#include "bw-profile.h"
#include "../../../dual/profiles.h"
#include <stdbool.h>

#include <stdio.h>
#include <sys/stat.h>
#include <string.h>

/* The checked-in table is only read during launch. Pack the records to
 * avoid three padding bytes per title in the fixed-size firmware image. */
static const struct __attribute__((packed)) {
    uint32_t game_code;
    uint8_t selector;
} defaults[] = {
#include "save-types.inc"
};

unsigned xulu_save_type(const uint8_t code[4])
{
    // Use the user's save database first. Entries are a four-byte game
    // code followed by a little-endian 32-bit selector.
    const bool special = !memcmp(code,"AZEJ",4) || !memcmp(code,"AZEK",4);
    FILE *file = fopen("fat:/dsystem/savetype.sdb", "rb");
    if (file) {
        uint8_t entry[8];
        while (fread(entry, 1, sizeof(entry), file) == sizeof(entry)) {
            if (!memcmp(entry, code, 4) && entry[4] <= 4 &&
                !entry[5] && !entry[6] && !entry[7]) {
                fclose(file);
                return !entry[4] && special ? 4 : entry[4];
            }
        }
        fclose(file);
    }

    // Save capacity is independent of the ARM7 matcher. Explicit profiles win.
    uint32_t identity;
    memcpy(&identity,code,4);
    if (special || bw_title(code) || dual_lookup(identity)) return 4;
    uint32_t key = (uint32_t)code[0] << 24 | (uint32_t)code[1] << 16 |
                   (uint32_t)code[2] << 8 | code[3];
    unsigned begin = 0, end = sizeof(defaults) / sizeof(defaults[0]);
    while (begin < end) {
        unsigned at = begin + (end - begin) / 2;
        if (defaults[at].game_code == key) return defaults[at].selector;
        if (defaults[at].game_code < key) begin = at + 1;
        else end = at;
    }
    // Unlisted titles still get a launch attempt with standard EEPROM.
    return 2;
}

// Explicit per-file opt-in for DS launches. Never rewrite the shared title database.
unsigned xulu_launch_selector(const char *path, const uint8_t code[4])
{
    char marker[512];
    const size_t n = strlen(path);
    struct stat st;
    if (n > 4 && n < sizeof(marker) && path[n-4] == '.') {
        memcpy(marker, path, n-4);
        memcpy(marker+n-4, ".4MB", 5);
        if (!stat(marker, &st) && S_ISREG(st.st_mode) && !st.st_size) return 4;
    }
    return xulu_save_type(code);
}
