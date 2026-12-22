#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "launch-check.h"

// Each B7 entry can describe just one aligned run. A pending block may
// supply that run from either physical block, but never both within a run.
static inline const char *nrio_menu_chunk(uint32_t lba, uint32_t used, uint32_t *address,
                                         bool (*resolve)(uint32_t, uint32_t *),
                                         uint32_t *failed_lba)
{
    *failed_lba = lba;
    if (!resolve(lba, address)) return "No mapped NAND address.";
    if (*address % NRIO_LAUNCH_CHUNK) return "Unaligned NAND address.";
    for (uint32_t i = 1; i < used; ++i) {
        uint32_t physical;
        *failed_lba = lba + i;
        if (!resolve(lba + i, &physical)) return "No mapped NAND address.";
        if (physical != *address + i * 512) return "Menu crosses NAND blocks.";
    }
    return NULL;
}
