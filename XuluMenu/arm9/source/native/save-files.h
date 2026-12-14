#ifndef XULU_NATIVE_SAVE_FILES_H
#define XULU_NATIVE_SAVE_FILES_H

#include "save-transport.h"

/* Commit the recorded game's SRAM if one is pending, then make the
 * selected game the new owner. Only standard, known save profiles. */
bool xulu_stage_native_save(const char *rom, const struct xulu_sram_bus *bus, unsigned selector);

bool xulu_stage_game_save(const char *rom, const struct xulu_sram_bus *bus,
                          unsigned selector, bool enhanced);

#endif
