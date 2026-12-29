#ifndef NRIO_CHECK_CART_NEXT_H
#define NRIO_CHECK_CART_NEXT_H

#include <stdbool.h>
#include "recovery/recovery-ui.h"

struct nrio_check_cart_findings {
    bool independent_storage, known_header, unstable_tail;
    bool no_map_cleanly, direct_game, known_firmware;
    bool fat_mounted, menu_files_missing, autorun;
    bool guide_available, read_error, menu_unknown;
};

static inline enum nrio_recovery_followup nrio_check_cart_next(struct nrio_check_cart_findings f)
{
    if (!f.independent_storage) return NRIO_FOLLOWUP_NONE;
    if (!f.known_header || f.read_error)
        return f.guide_available ? NRIO_FOLLOWUP_MANUAL : NRIO_FOLLOWUP_NONE;
    if (f.unstable_tail) return NRIO_FOLLOWUP_PADDING;
    if (f.no_map_cleanly && f.direct_game) return NRIO_FOLLOWUP_CONVERT;
    if (f.guide_available) {
        // A missing table is never permission to format. Identify and
        // recheck the actual firmware separately after the backup screen.
        if (f.autorun || f.menu_unknown) return NRIO_FOLLOWUP_MANUAL;
        if (f.fat_mounted) return NRIO_FOLLOWUP_READY;
        if (f.no_map_cleanly) return NRIO_FOLLOWUP_GUIDE;
        return NRIO_FOLLOWUP_MANUAL;
    }
    if (f.no_map_cleanly && f.known_firmware) return NRIO_FOLLOWUP_FORMAT;
    if (f.fat_mounted && f.menu_files_missing && !f.autorun) return NRIO_FOLLOWUP_MENU_FILES;
    return NRIO_FOLLOWUP_NONE;
}

#endif
