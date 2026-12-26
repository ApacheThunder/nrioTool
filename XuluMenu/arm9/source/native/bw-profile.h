#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

// The DS save adapter matches ARM7 independently of the game code. Native
// execution additionally needs a measured TWL layout and a save validator.
struct bw_profile_info {
    char code[5];
    uint32_t header_hash;
    uint8_t edition, language;
};

static inline const struct bw_profile_info *bw_title(const uint8_t *code)
{
    static const struct bw_profile_info profiles[] = {
        {"IRAI", 0xe932dde0, 20, 4},
        {"IRAO", 0x5775b5b7, 20, 2},
        {"IRBO", 0xb1e7d2be, 21, 2},
        {"IRAF", 0x4de9a8e3, 20, 3},
    };
    for (unsigned i=0; i<sizeof(profiles)/sizeof(*profiles); ++i)
        if (!memcmp(code,profiles[i].code,4)) return &profiles[i];
    return NULL;
}

enum { BW_NAME_BYTES = 256 };
#define BW_NOTE_SUFFIX ".dsi.SAV.xulu-restore"
static inline bool bw_save_name(char *out, const char *rom, const char *suffix)
{
    size_t n=strlen(rom);
    if (n<=4 || strcasecmp(rom+n-4,".nds") || n-4+strlen(suffix)>=BW_NAME_BYTES)
        return false;
    memcpy(out,rom,n-4);
    strcpy(out+n-4,suffix);
    return true;
}

static inline bool bw_supported(const char *name, const uint8_t *code, unsigned revision,
                                uint32_t bytes)
{
    const char *leaf=strrchr(name,'/');
    leaf=leaf?leaf+1:name;
    size_t len=strlen(leaf);
    (void)revision;
    return bw_title(code) && len>4 && len-4+sizeof(BW_NOTE_SUFFIX)<=BW_NAME_BYTES &&
           !strcasecmp(leaf+len-4,".nds") &&
           bytes>=0x40000 && bytes<=0x10000000;
}
