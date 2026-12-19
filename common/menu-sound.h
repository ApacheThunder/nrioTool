#pragma once

// The ARM9 owns these two immutable, cache-flushed sample buffers.
// Send a pointer only. Menu navigation never waits on a playback reply.
#define NRIO_CHIME_FIFO FIFO_USER_06
#define NRIO_CLICK_FIFO FIFO_USER_07
enum { NRIO_SAMPLE_RATE = 16384, NRIO_CHIME_BYTES = 4096, NRIO_CLICK_BYTES = 640 };
