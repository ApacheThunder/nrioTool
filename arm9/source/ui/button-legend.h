#ifndef NRIO_BUTTON_LEGEND_H
#define NRIO_BUTTON_LEGEND_H

#include <stdio.h>

/* Center a 30-column box. Don't print the right margin, since a newline
   after column 32 can make libnds wrap twice. */
static inline void nrio_button_legend_centered(const char *top, const char *middle, const char *bottom)
{
    puts(" +--------- BUTTONS ----------+");
    printf(" | %-26.26s |\n", top);
    if (middle) printf(" | %-26.26s |\n", middle);
    if (bottom) printf(" | %-26.26s |\n", bottom);
    printf(" +----------------------------+");
}

static inline void nrio_button_legend(const char *top, const char *bottom)
{
    nrio_button_legend_centered(top, bottom, NULL);
}

#endif
