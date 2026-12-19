#pragma once
#include <stdbool.h>
#include <stdint.h>

enum progress_state {
    REVIEW_UNKNOWN,
    REVIEW_SAME,
    REVIEW_NEWER,
    REVIEW_DIFFERENT,
    REVIEW_CONFLICT,
    REVIEW_UNSTABLE
};

struct save_stamp {
    uint32_t generation, sequence, seconds;
};
struct save_review {
    enum progress_state state;
    struct save_stamp disk, ram;
    bool diamond, pending, exported, eligible;
    unsigned target;
};

// The caller owns the returned buffer. Only an eligible result can be saved.
const char *nrio_review_label(enum progress_state state);
void nrio_compare_progress(struct save_review *r, const uint8_t *disk, const uint8_t *ram);
uint8_t *nrio_review_folder(const char *folder, struct save_review *result);
bool nrio_save_candidate(const struct save_review *r, const uint8_t *data, char folder[48]);
