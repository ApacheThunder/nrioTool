#include <nds.h>
#include <zlib.h>
#include "menu-audio.h"
static unsigned volume=4;
void menuVolume(unsigned level) { volume=level>4?4:level; }

#ifdef XULU_STANDALONE_TWL
#include "menu_dsi_bin.h"
#define BANK menu_dsi_bin
#else
#include "menu_ds_bin.h"
#define BANK menu_ds_bin
#endif

void menuCue(enum MenuCue cue)
{
    // Read-only, word-aligned clip bank. No filesystem or cart access.
    const u32 *header = (const u32 *)BANK;
    u32 start = header[1+cue], bytes = header[2+cue] - start;
    if (cue == MENU_BOOT) {
        // Keep the sample alive after the asynchronous ARM7 handoff to audio.
        static u8 pcm[24252] __attribute__((aligned(32)));
        uLongf length = sizeof(pcm);
        soundEnable();
        if (!volume) return;
        if (uncompress(pcm, &length, BANK+start, bytes) == Z_OK && length == sizeof(pcm)) {
            DC_FlushRange(pcm, sizeof(pcm));
            soundPlaySample(pcm, SoundFormat_8Bit, sizeof(pcm), 44100, 127*volume/4, 64, false, 0);
        }
        return;
    }
    if (volume) soundPlaySample(BANK+start, SoundFormat_ADPCM, bytes, header[0], 115*volume/4, 64, false, 0);
}
