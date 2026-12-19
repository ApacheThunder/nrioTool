#ifndef XULU_NATIVE_SAVE_TYPE_H
#define XULU_NATIVE_SAVE_TYPE_H

#include <stdint.h>

unsigned xulu_save_type(const uint8_t code[4]);
unsigned xulu_launch_selector(const char *path, const uint8_t code[4]);

#endif
