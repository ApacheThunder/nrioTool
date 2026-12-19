#include "launch-spinner.h"

// Stock XMenu draws nine rounded dots at (224,160) and cycles the eight
// outside colors every four frames. The text canvas starts at slot 128.
// Keep four fixed tiles and use palette bank 14, outside the text colors.
enum { FIRST = 96, TILE = 0xe000 | FIRST, PERIOD = 4 };
static volatile uint16_t *indicator, *palette;
static volatile unsigned elapsed;
static unsigned phase;
static uint16_t colors[9];

void xulu_spinner_colors(const uint16_t *values)
{
    for (unsigned i = 0; i < 9; ++i) colors[i] = values[i] & 0x7fff;
}

void xulu_spinner_init(volatile uint16_t *map, volatile uint16_t *tiles,
                       volatile uint16_t *bgPalette)
{
    static const uint16_t defaults[] = XULU_WAIT_COLORS;
    static const uint8_t positions[] = {0,5,10,90,170,165,160,80,85};
    indicator = map + 20*32 + 28;
    palette = bgPalette + 14*16 + 1;
    xulu_spinner_colors(defaults);
    phase = elapsed = 0;
    tiles += FIRST*16;
    for (unsigned i = 0; i < 64; ++i) tiles[i] = 0;
    for (unsigned dot = 0; dot < 9; ++dot) {
        unsigned left = positions[dot] % 16, top = positions[dot] / 16;
        for (unsigned y = top; y < top+4; ++y)
            for (unsigned x = left; x < left+4; ++x) {
                if ((x==left || x==left+3) && (y==top || y==top+3)) continue;
                unsigned tile = (y/8)*2 + x/8;
                tiles[tile*16 + (y%8)*2 + (x%8)/4] |= (dot+1) << (4*(x%4));
            }
    }
}

// VBlank limits the update rate. Only completed work advances the colors.
void xulu_spinner_vblank(void)
{
    if (elapsed < PERIOD) ++elapsed;
}

static void advance(void)
{
    elapsed = 0;
    for (unsigned i = 0; i < 8; ++i) palette[i] = colors[(i+phase)%8];
    phase = (phase+1)%8;
}

void xulu_spinner_step(void)
{
    if (!indicator) return;
    advance();
    palette[8] = colors[8];
    indicator[0] = TILE;
    indicator[1] = TILE+1;
    indicator[32] = TILE+2;
    indicator[33] = TILE+3;
}

void xulu_spinner_progress(void)
{
    if (elapsed < PERIOD || !indicator) return;
    // Clearing the console or displaying a message here retires the dots.
    if (indicator[0] == TILE && indicator[1] == TILE+1 &&
        indicator[32] == TILE+2 && indicator[33] == TILE+3) advance();
}
