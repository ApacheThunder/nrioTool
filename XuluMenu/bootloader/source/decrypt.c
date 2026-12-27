#include "decrypt.h"
#include <string.h>
#include "key1.h"

#define KEYSIZE 0x1048

static uint32_t keycode[3];
/* 4KB key schedule in BSS. VRAM region was expanded to fit. */
static uint32_t keybuf[KEYSIZE / sizeof(uint32_t)];

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t bswap32(uint32_t in)
{
    return (in >> 24) | ((in >> 8) & 0xff00) | ((in << 8) & 0xff0000) | (in << 24);
}

/* Standard NDS Blowfish decrypt (inverse of crypt_64bit_up). */
static void crypt_64bit_down(uint32_t *ptr)
{
    uint32_t y = ptr[0];
    uint32_t x = ptr[1];
    uint32_t z;

    for (int i = 0x11; i > 0x01; --i) {
        z = keybuf[i] ^ x;
        x = keybuf[0x012 + ((z >> 24) & 0xff)];
        x = keybuf[0x112 + ((z >> 16) & 0xff)] + x;
        x = keybuf[0x212 + ((z >> 8) & 0xff)] ^ x;
        x = keybuf[0x312 + (z & 0xff)] + x;
        x = y ^ x;
        y = z;
    }

    ptr[0] = x ^ keybuf[0x01];
    ptr[1] = y ^ keybuf[0x00];
}

static void crypt_64bit_up(uint32_t *ptr)
{
    uint32_t x = ptr[1];
    uint32_t y = ptr[0];
    uint32_t z;

    for (int i = 0; i < 0x10; ++i) {
        z = keybuf[i] ^ x;
        x = keybuf[0x012 + ((z >> 24) & 0xff)];
        x = keybuf[0x112 + ((z >> 16) & 0xff)] + x;
        x = keybuf[0x212 + ((z >> 8) & 0xff)] ^ x;
        x = keybuf[0x312 + (z & 0xff)] + x;
        x = y ^ x;
        y = z;
    }

    ptr[0] = x ^ keybuf[0x10];
    ptr[1] = y ^ keybuf[0x11];
}

static void apply_keycode(uint32_t modulo)
{
    uint32_t scratch[2] = {0, 0};
    modulo /= sizeof(*keycode);
    crypt_64bit_up(&keycode[1]);
    crypt_64bit_up(&keycode[0]);
    for (unsigned i = 0; i < 0x12; ++i)
        keybuf[i] ^= bswap32(keycode[i % modulo]);
    for (unsigned i = 0; i < 0x412; i += 2) {
        crypt_64bit_up(scratch);
        keybuf[i] = scratch[1];
        keybuf[i + 1] = scratch[0];
    }
}

static void init_keycode(uint32_t idcode, unsigned level, uint32_t modulo)
{
    memcpy(keybuf, gEncrData, KEYSIZE);
    keycode[0] = idcode;
    keycode[1] = idcode / 2;
    keycode[2] = idcode * 2;
    if (level >= 1) apply_keycode(modulo);
    if (level >= 2) apply_keycode(modulo);
    keycode[1] *= 2;
    keycode[2] /= 2;
    if (level >= 3) apply_keycode(modulo);
}

static int is_encry_obj(const uint8_t *p)
{
    return p[0] == 'e' && p[1] == 'n' && p[2] == 'c' && p[3] == 'r' &&
           p[4] == 'y' && p[5] == 'O' && p[6] == 'b' && p[7] == 'j';
}

static void destroy_id(uint8_t *arm9)
{
    uint32_t *w = (uint32_t *)arm9;
    w[0] = 0xe7ffdeff;
    w[1] = 0xe7ffdeff;
}

static uint16_t crc16(const uint8_t *data, uint32_t len, uint16_t crc)
{
    for (uint32_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int j = 0; j < 8; ++j)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}

static void decrypt_first_2k(uint8_t *arm9, uint32_t gamecode)
{
    init_keycode(gamecode, 2, 8);
    crypt_64bit_down((uint32_t *)arm9);
    init_keycode(gamecode, 3, 8);
    for (uint32_t i = 0; i < 0x800; i += 8)
        crypt_64bit_down((uint32_t *)(arm9 + i));
}

static void encrypt_first_2k(uint8_t *arm9, uint32_t gamecode)
{
    /* Inverse of decrypt_first_2k. */
    init_keycode(gamecode, 3, 8);
    for (uint32_t i = 0; i < 0x800; i += 8)
        crypt_64bit_up((uint32_t *)(arm9 + i));
    init_keycode(gamecode, 2, 8);
    crypt_64bit_up((uint32_t *)arm9);
}

void xulu_decrypt_secure_area(uint8_t *arm9, uint32_t arm9_len,
                              const uint8_t header[0x170])
{
    const uint32_t arm9_src = le32(header + 0x20);
    const uint32_t gamecode = le32(header + 0x0c);
    const uint16_t secure_crc = le16(header + 0x6c);
    /* Standard DS secure area occupies the first 2KB of the ARM9 ROM image. */
    if (arm9_len < 0x800 || arm9_src != 0x4000) return;

    uint32_t *words = (uint32_t *)arm9;
    if (words[0] == 0xe7ffdeff && words[1] == 0xe7ffdeff) return;
    if (is_encry_obj(arm9)) {
        destroy_id(arm9);
        return;
    }

    /* Encrypted dump: decrypt and verify. If it doesn't verify, roll back so a
     * nonstandard/already-decrypted image is left untouched. */
    decrypt_first_2k(arm9, gamecode);
    if (is_encry_obj(arm9)) {
        destroy_id(arm9);
        return;
    }
    if (arm9_len >= 0x4000 && crc16(arm9, 0x4000, 0xFFFF) == secure_crc) {
        /* Nonstandard decrypted ID but valid secure-area CRC: keep decrypted. */
        return;
    }

    encrypt_first_2k(arm9, gamecode);
}
