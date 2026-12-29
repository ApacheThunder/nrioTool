#pragma once
#include <string.h>
#include "ui.h"

// Six report rows plus three help rows fit at native 18-pixel spacing.
enum { CART_ROWS = 6, CART_COLS = 31 };
struct cart_window {
    char text[CART_ROWS][CART_COLS+1];
    unsigned count;
};

// Count the complete wrapped page but only store the visible window.
// Preserve unbroken hex strings, splitting only if the token itself is too wide.
static inline void cart_wrap(struct cart_window *window, unsigned offset, const char *s)
{
    while (*s) {
        while (*s==' ') ++s;
        if (!*s) break;
        char row[CART_COLS+1];
        unsigned n=0, space=0;
        while (n<CART_COLS && s[n]) {
            row[n]=s[n];
            row[n+1]=0;
            if (WorkspaceTextWidth(row)>230) break;
            if (s[n]==' ') space=n;
            ++n;
        }
        if (s[n] && s[n]!=' ' && space) n=space;
        if (!n) n=1;
        row[n]=0;
        unsigned index=window->count++;
        if (index>=offset && index-offset<CART_ROWS)
            memcpy(window->text[index-offset],row,n+1);
        s+=n;
    }
}
