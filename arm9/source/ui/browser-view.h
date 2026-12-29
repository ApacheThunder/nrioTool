#pragma once

#include <stdbool.h>

// The renderer and stylus use the same pixel bounds. Right/bottom are exclusive.
enum { BROWSER_ROWS=6, TAB_Y=3, TAB_H=21, PATH_Y=25, ROW_Y=42, ROW_H=18,
       BAR_Y=167, BAR_H=23, PAGE_X=226, PAGE_W=24, PAGE_H=51 };
enum { ACTION_ROWS=7, ACTION_Y=32, ACTION_STEP=21, ACTION_H=20,
       BACK_X=186, BACK_Y=3, BACK_W=64, BACK_H=22 };
struct BrowserActions {
    const char *labels[ACTION_ROWS];
    unsigned count, selected;
};
static inline unsigned action_top(unsigned count) {
    return ACTION_Y+(ACTION_ROWS-count)*ACTION_STEP/2;
}
static inline unsigned action_hit(unsigned x,unsigned y,unsigned count) {
    unsigned top=action_top(count);
    if (x<6 || x>=250 || y<top) return ACTION_ROWS;
    unsigned row=(y-top)/ACTION_STEP;
    return row<count && (y-top)%ACTION_STEP<ACTION_H ? row : (unsigned)ACTION_ROWS;
}
static inline bool action_back(unsigned x,unsigned y) {
    return x>=BACK_X && x<BACK_X+BACK_W && y>=BACK_Y && y<BACK_Y+BACK_H;
}
struct BrowserRow { const char *name; bool folder,marked; };
struct BrowserView {
    const char *tabs[3], *path, *status;
    struct BrowserRow rows[BROWSER_ROWS];
    unsigned tab, tabCount, total, selected;
    bool retry, opened, atRoot, queued, actions, readOnly;
};
static inline unsigned browser_width(unsigned count) { return count>BROWSER_ROWS ? 216 : 244; }
static inline unsigned browser_tab_width(unsigned tabs) { return 244/tabs; }
static inline unsigned browser_row_hit(unsigned x,unsigned y,unsigned count) {
    if (x<6 || x>=6+browser_width(count) || y<ROW_Y || y>=ROW_Y+BROWSER_ROWS*ROW_H)
        return BROWSER_ROWS;
    return (y-ROW_Y)/ROW_H;
}
static inline bool browser_tab_hit(unsigned x,unsigned y,unsigned tabs,unsigned i) {
    unsigned w=browser_tab_width(tabs);
    return y>=TAB_Y && y<TAB_Y+TAB_H && x>=6+i*w && x<6+(i+1)*w-2;
}
static inline bool browser_page_hit(unsigned x,unsigned y,bool next) {
    unsigned top=ROW_Y+(next?57:0);
    return x>=PAGE_X && x<PAGE_X+PAGE_W && y>=top && y<top+PAGE_H;
}
enum browser_button { BROWSE_UP, BROWSE_ACTIONS, BROWSE_NEW_PASTE, BROWSE_EXIT };
static const struct { unsigned x, w; } toolbar[] = {
    {6,48}, {58,76}, {138,60}, {202,48}
};

#ifdef __cplusplus
extern "C" {
#endif
// Negative percent and focus select a plain message. The caller retains
// all strings until the frame has been copied to VRAM.
void BrowserDialog(const char *title, const char *body, const char *controls, int percent, int focus);
void DrawBrowser(const struct BrowserView *view, const struct BrowserActions *actions);
#ifdef __cplusplus
}
#endif
