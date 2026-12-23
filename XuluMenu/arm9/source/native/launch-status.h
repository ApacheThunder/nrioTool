#pragma once
#include <stdio.h>
#include <stdbool.h>
#include "launch-spinner.h"

#if defined(ARM9) && defined(XULU_MENU)
#ifdef __cplusplus
extern "C"
#endif
bool xulu_verbose_launch(void);
#define XULU_VERBOSE xulu_verbose_launch()
#else
// Preserve the separate recovery build and host diagnostic output.
#define XULU_VERBOSE 1
#endif

// Keep the status at the left margin and leave errors and prompts below it.
#ifdef ARM9
#define XULU_HOME "\x1b[2J"
#ifdef XULU_BRIDGE
#define XULU_NEXT() ((void)0)
#else
#define XULU_NEXT() xulu_spinner_step()
#endif
#define XULU_PRINT iprintf
#else
#define XULU_HOME ""
#define XULU_NEXT() ((void)0)
#define XULU_PRINT printf
#endif
#define XULU_STEP(text) do { puts(XULU_HOME text); XULU_NEXT(); } while (0)
#define XULU_COUNT(fmt, ...) do { XULU_PRINT(XULU_HOME fmt, __VA_ARGS__); XULU_NEXT(); } while (0)

static inline void xulu_start_status(unsigned selector, unsigned overlay)
{
    if (selector == 4 && !overlay) XULU_STEP("No patch! Save may be lost.");
    else XULU_STEP("Starting game...");
}
