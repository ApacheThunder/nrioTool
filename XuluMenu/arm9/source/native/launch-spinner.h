#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// RGB555 ramp from the stock [WAITICO] section, including the fixed center.
#define XULU_WAIT_COLORS {0x7c00,0x7c63,0x7cc6,0x7d29,0x7d8c,0x7def,0x7e52,0x7eb5,0x7cc6}
void xulu_spinner_colors(const uint16_t *values);
void xulu_spinner_init(volatile uint16_t *map, volatile uint16_t *tiles,
                       volatile uint16_t *bgPalette);
void xulu_spinner_vblank(void);
void xulu_spinner_step(void);
void xulu_spinner_progress(void);

#ifdef __cplusplus
}
#endif

#if defined(ARM9) && !defined(XULU_BRIDGE)
#define XULU_PROGRESS() xulu_spinner_progress()
#else
#define XULU_PROGRESS() ((void)0)
#endif
