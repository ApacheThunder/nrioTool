#ifndef XULU_DECRYPT_H
#define XULU_DECRYPT_H

#include <stdint.h>

void xulu_decrypt_secure_area(uint8_t *arm9, uint32_t arm9_len,
                              const uint8_t header[0x170]);

#endif
