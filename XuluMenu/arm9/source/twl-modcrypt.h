#ifndef XULU_TWL_MODCRYPT_H
#define XULU_TWL_MODCRYPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { XULU_TWL_HEADER_BYTES = 0x1000 };

struct xulu_twl_crypto_range {
    uint32_t start, length;
    uint8_t counter[16];
};

struct xulu_twl_modcrypt {
    uint8_t round_key[176];
    uint8_t sbox[256];
    struct xulu_twl_crypto_range ranges[2];
};

bool xulu_twl_modcrypt_init(struct xulu_twl_modcrypt *crypto,
                            const uint8_t header[XULU_TWL_HEADER_BYTES], uint32_t rom_size);
bool xulu_twl_modcrypt_apply(const struct xulu_twl_modcrypt *crypto, uint32_t offset,
                             uint8_t *data, size_t length);

#endif
