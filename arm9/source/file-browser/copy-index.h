#pragma once
#include "b7-cache.h"

// Observe the actual driver reads during file verification. A cache hit
// in libfat is not evidence of a physical read, so leave it unverified.
struct copy_window {
    uint32_t lba, first, next;
    bool bad;
};
struct copy_observer {
    struct copy_window block[2];
    unsigned count;
};
extern struct copy_observer nrio_observer;

static inline void copy_observe(struct copy_observer *obs, uint32_t lba,
                                uint32_t physical, unsigned ecc)
{
    for (unsigned i=0; i<obs->count; ++i) {
        struct copy_window *w=&obs->block[i];
        uint32_t delta=lba-w->lba;
        if (delta>=32) continue;
        if (!delta) w->first=physical;
        if (ecc || delta!=w->next || physical!=w->first+512*delta) w->bad=true;
        ++w->next;
    }
}

static inline uint32_t copy_tag(const struct copy_window *w)
{
    if (w->bad || w->next!=32 || !w->first || (w->first&16383)) return 1;
    return b7_tag(w->first);
}
