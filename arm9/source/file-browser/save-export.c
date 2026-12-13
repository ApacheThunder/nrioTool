#include "save-export.h"
#include <stdio.h>
#include <string.h>

// XuluMenu's decoder for XMenu's three lengths, CRCs and paths.
// A leading backslash denotes a banked save, outside the single SRAM window.
static uint16_t checksum(const uint8_t *p, size_t n)
{
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
    }
    return crc;
}

static uint16_t get_word(const uint8_t *p)
{
    return (uint16_t)p[0] | (uint16_t)p[1] << 8;
}

static bool valid_path(const char *p)
{
    size_t size = strlen(p);
    if (size < 6 || size >= NRIO_SAVE_NAME || p[0] != '/' ||
        p[1] == '/' || strchr(p, ':') || strchr(p, '\\')) return false;
    for (const char *q = p + 1; *q;) {
        const char *end = strchr(q, '/');
        size_t len = end ? (size_t)(end - q) : strlen(q);
        if (!len || (len == 1 && q[0] == '.') || (len == 2 && q[0] == '.' && q[1] == '.'))
            return false;
        if (!end) break;
        q = end + 1;
    }
    return p[size - 4] == '.' && (p[size - 3] == 'S' || p[size - 3] == 's') &&
           (p[size - 2] == 'A' || p[size - 2] == 'a') && (p[size - 1] == 'V' || p[size - 1] == 'v');
}

static bool parse_record(const uint8_t *record, size_t bytes, char out[NRIO_SAVE_NAME])
{
    if (!record || !out || bytes < 12) return false;
    uint16_t a = get_word(record), b = get_word(record + 2), c = get_word(record + 4);
    uint16_t n = a == b || a == c ? a : b == c ? b : 0;
    if (!n || n > NRIO_SAVE_NAME || bytes < 12 + (size_t)n * 3) return false;
    // Stock reads up to 0x3000 bytes and trusts the lengths and CRCs,
    // not any bytes left after the third copy by an older record.
    a = get_word(record + 6);
    b = get_word(record + 8);
    c = get_word(record + 10);
    if (a != b && a != c && b != c) return false;
    const uint16_t crc = a == b || a == c ? a : b;
    const uint8_t *chosen = NULL;
    for (unsigned i = 0; i < 3; ++i) {
        const uint8_t *p = record + 12 + i * n;
        if (p[n - 1] || memchr(p, 0, n - 1) || checksum(p, n) != crc ||
            !valid_path((const char *)p)) continue;
        if (chosen && memcmp(chosen, p, n)) return false;
        chosen = p;
    }
    if (!chosen) return false;
    memcpy(out, chosen, n);
    return true;
}

bool nrio_pending_save(char path[NRIO_SAVE_NAME])
{
    static uint8_t data[12 + 3 * NRIO_SAVE_NAME];
    FILE *file = fopen("cart:/dsystem/lastsave.sdb", "rb");
    if (!file) return false;
    size_t n = fread(data, 1, sizeof(data), file);
    bool ok = !ferror(file);
    return fclose(file) == 0 && ok && parse_record(data, n, path);
}
