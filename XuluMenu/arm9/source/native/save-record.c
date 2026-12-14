#include "save-record.h"

#include <string.h>
#include <strings.h>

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
    if (size < 6 || size >= XULU_SAVE_PATH_BYTES || p[0] != '/' ||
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

bool xulu_stock_save_path(const char *rom, char out[XULU_SAVE_PATH_BYTES])
{
    if (!rom || !out) return false;
    if (!strncmp(rom, "fat:/", 5)) rom += 4;
    size_t length = strlen(rom);
    const char *suffix = strrchr(rom, '.');
    if (!suffix || length < 6 || length >= XULU_SAVE_PATH_BYTES ||
        suffix != rom + length - 4 ||
        (strcasecmp(suffix, ".nds") && strcasecmp(suffix, ".srl") &&
         strcasecmp(suffix, ".dsi") && strcasecmp(suffix, ".app")))
        return false;
    memcpy(out, rom, length - 4);
    memcpy(out + length - 4, ".SAV", 5);
    return valid_path(out);
}

size_t xulu_stock_save_record(const char *path, uint8_t out[XULU_SAVE_RECORD_BYTES])
{
    if (!path || !out || !valid_path(path)) return 0;
    size_t n = strlen(path) + 1;
    uint16_t crc = checksum((const uint8_t *)path, n);
    for (unsigned i = 0; i < 3; ++i) {
        out[i * 2] = n;
        out[i * 2 + 1] = n >> 8;
        out[6 + i * 2] = crc;
        out[7 + i * 2] = crc >> 8;
        memcpy(out + 12 + i * n, path, n);
    }
    return 12 + n * 3;
}

bool xulu_stock_save_parse(const uint8_t *record, size_t bytes, char out[XULU_SAVE_PATH_BYTES])
{
    if (!record || !out || bytes < 12) return false;
    uint16_t a = get_word(record), b = get_word(record + 2), c = get_word(record + 4);
    uint16_t n = a == b || a == c ? a : b == c ? b : 0;
    if (!n || n > XULU_SAVE_PATH_BYTES || bytes < 12 + (size_t)n * 3) return false;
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
