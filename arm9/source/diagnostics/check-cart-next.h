#ifndef NRIO_CHECK_CART_NEXT_H
#define NRIO_CHECK_CART_NEXT_H

#include <stdbool.h>
#include "recovery/recovery-ui.h"

struct nrio_check_cart_findings {
    bool independent_storage, known_header, unstable_tail;
    bool no_map_cleanly, direct_game, known_firmware;
    bool fat_mounted, menu_files_missing, autorun;
};

static inline enum nrio_recovery_followup nrio_check_cart_next(struct nrio_check_cart_findings f)
{
    if (!f.independent_storage || !f.known_header) return NRIO_FOLLOWUP_NONE;
    if (f.unstable_tail) return NRIO_FOLLOWUP_PADDING;
    if (f.no_map_cleanly && f.direct_game) return NRIO_FOLLOWUP_CONVERT;
    if (f.no_map_cleanly && f.known_firmware) return NRIO_FOLLOWUP_FORMAT;
    if (f.fat_mounted && f.menu_files_missing && !f.autorun) return NRIO_FOLLOWUP_MENU_FILES;
    return NRIO_FOLLOWUP_NONE;
}

#endif
