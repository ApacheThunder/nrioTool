#pragma once
#include "save-review.h"
#include "../../../XuluMenu/arm9/source/native/banked.h"
#include "../../../XuluMenu/arm9/source/native/save-record.h"

struct snapshot_result {
    char folder[48];
    char owner[XULU_SAVE_PATH_BYTES];
    unsigned files, warnings;
    bool banked, exported, matched_disk;
    enum bank_state banks[2];
    bool stable_sram;
    struct save_review review;
};

// An optional selection is only a comparison file, never evidence of ownership.
bool nrio_snapshot(struct snapshot_result *result, const struct bank_device *device,
                   const char *comparison);
void nrio_snapshot_menu(void);
