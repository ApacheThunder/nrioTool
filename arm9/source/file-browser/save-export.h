#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { NRIO_SAVE_WINDOW = 0x40000, NRIO_SAVE_NAME = 256 };

bool nrio_pending_save(char path[NRIO_SAVE_NAME]);
bool nrio_read_raw_window(uint8_t *out);
bool nrio_read_save_window(uint8_t *out);
