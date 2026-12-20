#ifndef NRIO_TRANSFER_ETA_H
#define NRIO_TRANSFER_ETA_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

enum transfer_phase { ETA_COPY, ETA_RESUME, ETA_VERIFY };
struct transfer_eta {
    uint64_t bytes, rate;
    uint32_t frame;
    enum transfer_phase phase;
};

// Count only bytes processed in this pass. Checking retained data can be
// much faster than writing new data. Start a fresh sample at that boundary.
static inline bool eta_sample(struct transfer_eta *e, enum transfer_phase phase,
                              uint64_t done, uint32_t frame)
{
    if (!done || phase != e->phase || done < e->bytes) {
        *e = (struct transfer_eta){.bytes=done, .frame=frame, .phase=phase};
        return true;
    }
    uint32_t frames = frame - e->frame;
    if (frames < 60) return false;
    uint64_t rate = (done - e->bytes) * 60 / frames;
    e->rate = e->rate ? (3 * e->rate + rate) / 4 : rate;
    e->frame = frame;
    e->bytes = done;
    return true;
}

// Fits the 30 visible columns of the transfer screen.
static inline void eta_text(char out[31], const struct transfer_eta *e, uint64_t left)
{
    const char *label = e->phase == ETA_VERIFY ? "Verify" : e->phase == ETA_RESUME ? "Resume" : "Copy";
    if (!left || !e->rate) {
        snprintf(out, 31, "%s ETA %s", label, left ? "--:--" : "00:00");
        return;
    }
    uint64_t seconds = 1 + (left - 1) / e->rate;
    char time[9];
    if (seconds >= 360000)
        snprintf(time, sizeof(time), "99h+");
    else if (seconds >= 3600)
        snprintf(time, sizeof(time), "%u:%02u:%02u", (unsigned)(seconds / 3600),
                 (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
    else
        snprintf(time, sizeof(time), "%02u:%02u", (unsigned)(seconds / 60), (unsigned)(seconds % 60));

    unsigned kib = (unsigned)(e->rate / 1024);
    if (kib >= 10000)
        snprintf(out, 31, "%s ETA %s %u MiB/s", label, time, kib / 1024 > 9999 ? 9999 : kib / 1024);
    else if (kib)
        snprintf(out, 31, "%s ETA %s %u KiB/s", label, time, kib);
    else
        snprintf(out, 31, "%s ETA %s <1 KiB/s", label, time);
}
#endif
