#ifndef XULU_SAVE_RECORD_H
#define XULU_SAVE_RECORD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { XULU_SAVE_PATH_BYTES = 256, XULU_SAVE_RECORD_BYTES = 12 + 3 * XULU_SAVE_PATH_BYTES };

// XMenu's ordinary save path replaces the ROM extension with ".SAV".
bool xulu_stock_save_path(const char *rom, char out[XULU_SAVE_PATH_BYTES]);
// lastsave.sdb encodes three lengths, three BIOS CRCs, and three path copies.
size_t xulu_stock_save_record(const char *path, uint8_t out[XULU_SAVE_RECORD_BYTES]);
bool xulu_stock_save_parse(const uint8_t *record, size_t bytes, char out[XULU_SAVE_PATH_BYTES]);

size_t xulu_bank_record(const char *path, uint8_t out[XULU_SAVE_RECORD_BYTES]);
bool xulu_parse_record(const uint8_t *record, size_t bytes, char out[XULU_SAVE_PATH_BYTES], bool *banked);
#endif
