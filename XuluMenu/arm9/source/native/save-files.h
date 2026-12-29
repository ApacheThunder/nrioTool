#ifndef XULU_NATIVE_SAVE_FILES_H
#define XULU_NATIVE_SAVE_FILES_H

#include "save-transport.h"
#include "launch.h"

#define XULU_PAD_PATH "fat:/DSYSTEM/XULUPAD.BIN"

void xulu_set_shared_save(bool enabled);
bool xulu_create_fix(const char *, const uint8_t *, unsigned);
bool xulu_write_fix(const char *, const uint8_t *, unsigned);

/* Commit the recorded game's SRAM if one is pending, then make the
 * selected game the new owner. Selector 4 requires a verified stock bank pair and valid backing data. */
bool xulu_stage_native_save(const char *rom, const struct xulu_sram_bus *bus, unsigned selector);

bool xulu_stage_game_save(const char *rom, const struct xulu_sram_bus *bus,
                          unsigned selector, bool enhanced);

// The overlay decision belongs to this launch only. Never infer it from a stale file.
enum xulu_stage_result xulu_stage_launch_save(const char *rom, const struct xulu_sram_bus *bus,
                            unsigned selector, bool enhanced, unsigned *overlay);

#endif
