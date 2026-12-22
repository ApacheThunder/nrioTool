#pragma once
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

enum { HB_INVALID = -1, HB_NONE, HB_MANAGED, HB_RAW };

// No game-code lookup. Homebrew often shares #### or an empty code.
// A sibling tool.nds.savtype can explicitly request stock 2 Mbit saves.
static int homebrew_profile(const char *path, unsigned long size)
{
    const unsigned long expected = size == 131072 ? 0xbeb19b72UL :
                                   size == 308288 ? 0xdefcf224UL : 0;
    if (expected) {
        FILE *f = fopen(path, "rb");
        if (!f) return HB_INVALID;
        unsigned char block[1024];
        unsigned long crc = 0, left = size;
        while (left) {
            unsigned n = left > sizeof block ? sizeof block : left;
            if (fread(block, 1, n, f) != n) break;
            crc = crc32(crc, block, n);
            left -= n;
        }
        if (fclose(f) || left) return HB_INVALID;
        // Never seed a retention test from disk, even with a sidecar.
        if (crc == expected) return HB_RAW;
    }
    char name[1024 + sizeof ".savtype"];
    if (strlen(path) > 1024) return HB_NONE;
    strcpy(name, path);
    strcat(name, ".savtype");
    struct stat st;
    if (stat(name, &st)) return errno == ENOENT ? HB_NONE : HB_INVALID;
    if (!S_ISREG(st.st_mode) || st.st_size < 1 || st.st_size > 6) return HB_INVALID;
    FILE *f = fopen(name, "rb");
    if (!f) return HB_INVALID;
    char buf[7];
    size_t len = fread(buf, 1, sizeof buf, f);
    int failed = ferror(f);
    if (fclose(f) || failed || len != (size_t)st.st_size) return HB_INVALID;
    if (len && buf[len-1] == '\n') --len;
    if (len && buf[len-1] == '\r') --len;
    if (len == 1 && buf[0] == '3') return HB_MANAGED;
    if (len == 4 && !memcmp(buf, "raw3", 4)) return HB_RAW;
    return HB_INVALID;
}
