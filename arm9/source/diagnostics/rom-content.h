#pragma once
#include "../../../XuluMenu/arm9/source/dsi-content.h"

static inline const char *nrio_part_label(enum dsi_part part)
{
    switch (part) {
    case DSI_PRESENT: return "present";
    case DSI_MISSING: return "missing";
    case DSI_BLANK: return "blank";
    case DSI_REPEAT: return "repeated-4K";
    default: return "read-error";
    }
}

static inline const char *nrio_content_action(const struct dsi_review *r, unsigned unit)
{
    if (r->arm9i==DSI_IO || r->arm7i==DSI_IO) return "DSi read error. Check media.";
    if (r->arm9i || r->arm7i) {
        if (unit==3) return "Incomplete ROM. DSi only.";
        if (!r->ntr || r->nand) return "Incomplete ROM. Check backup.";
        return "Incomplete ROM. Try DS mode.";
    }
    if (unit==3) return "DSi only. Check in XuluMenu.";
    return "Verify launch in XuluMenu.";
}
