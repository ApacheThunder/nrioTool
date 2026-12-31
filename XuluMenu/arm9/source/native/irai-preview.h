#pragma once
#include "../../../common/twl-native-boot.h"
#include "banked.h"
#include "save-transport.h"

// Verify the profile and save before handoff. Only write-enabled builds can restore banks.
bool irai_preview_storage(const char *path, const struct xulu_sram_bus *bus,
                          uint8_t *image, int *active);
bool irai_preview_prepare(const char *path, struct xulu_twl_staging *stage,
                          const struct xulu_twl_segment *arm);
#ifdef XULU_IRAI_WRITE
// A switch needs the newly staged worker and both physical halves restored.
enum { IRAI_RESTORE = -2 };
bool bw_needs_first_save(const char *path, const uint8_t *code);
bool irai_restore_banks(const uint8_t *image, const char *path);
bool irai_trial_begin(const char *cwd, const char *path, const uint8_t *code);
#endif
