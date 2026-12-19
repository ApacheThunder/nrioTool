#include <nds.h>
#include "menu-sound.h"
#include "../../../common/menu-sound.h"

namespace {
alignas(32) signed char chime[NRIO_CHIME_BYTES];
alignas(32) signed char click[NRIO_CLICK_BYTES];
bool ready;

// A short attack and a decaying envelope keep the note edges quiet.
void note(signed char *dst, unsigned samples, unsigned hz, unsigned level) {
    static constexpr signed char wave[] = {
        0,25,49,71,90,106,117,125,127,125,117,106,90,71,49,25,
        0,-25,-49,-71,-90,-106,-117,-125,-127,-125,-117,-106,-90,-71,-49,-25
    };
    unsigned phase = 0;
    const unsigned step = hz * (65536 / NRIO_SAMPLE_RATE);
    for (unsigned i=0; i<samples; ++i, phase+=step) {
        unsigned gain = level * (samples-1-i) / samples;
        if (i<48) gain = gain*i/48;
        dst[i] = wave[(phase>>11)&31] * int(gain) / 128;
    }
}
}

void nrioMenuChime() {
    if (ready) return;
    note(chime, 1536, 659, 79);
    note(chime+1536, sizeof(chime)-1536, 988, 72);
    note(click, sizeof(click), 1175, 55);
    DC_FlushRange(chime, sizeof(chime));
    DC_FlushRange(click, sizeof(click));
    soundEnable();
    ready = true;
    fifoSendAddress(NRIO_CHIME_FIFO, chime);
}

void nrioMenuClick() {
    if (ready) fifoSendAddress(NRIO_CLICK_FIFO, click);
}
