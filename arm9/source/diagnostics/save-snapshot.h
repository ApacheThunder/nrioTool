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
bool nrio_snapshot_sram(struct snapshot_result *result);
void nrio_raw_sram_menu(void);
void nrio_snapshot_menu(void);

enum retention_result { RETAIN_ERROR, RETAIN_UNSTABLE, RETAIN_UNIFORM, RETAIN_CAPTURED,
                        RETAIN_SAME, RETAIN_CHANGED };
struct retention_report {
    unsigned changed_bytes, changed_bits, first_byte;
    bool uniform_now;
};
enum retention_result nrio_retention(bool capture, char folder[48], struct retention_report *report);
void nrio_retention_menu(void);
