#ifndef UI_H
#define UI_H

#ifdef __cplusplus
extern "C" {
#endif

enum { MENU_CONSOLE_TOP = 2, MENU_CONTROLS_ROW = 22 };

void SelectTopConsole(void);
void SelectBotConsole(void);
int BottomConsoleRow(void);
void BottomConsoleQueuedColor(bool enabled);
/* Bottom-only file workspace. Coordinates are pixels; rect x/width are even. */
enum { WORK_BG = 1, WORK_PANEL, WORK_KEY, WORK_EDGE, WORK_FOCUS, WORK_ACCENT, WORK_INPUT };
void DrawPicker(const char *title, const char *const *names, unsigned count,
                unsigned first, unsigned selected, bool exits);
void WorkspaceBegin(void);
void WorkspaceEnd(void);
void WorkspaceRect(unsigned x, unsigned y, unsigned w, unsigned h, unsigned color);
void WorkspaceAt(unsigned x, unsigned y);
unsigned WorkspaceTextWidth(const char *text);
void WorkspaceLabel(unsigned x, unsigned y, unsigned width, const char *text,
                    unsigned background, bool queued, int offset);
void WorkspaceFooter(const char *label);
void WorkspaceButton(unsigned x, unsigned y, unsigned w, unsigned h, const char *label, bool focused);
/* Temporarily replace the top art with the debug background and restore it on exit. */
void TopDebugOverlayBegin(void);
void BrowserHelp(const char *title, const char *first, const char *second, const char *third,
                 const char *detail, const char *name);
void TopDebugOverlayEnd(void);
/* Menu pickers shade the existing bottom artwork instead of replacing it. */
void MenuCanvasBegin(void);
void MenuCanvasEnd(void);
void MenuCanvasShade(unsigned x, unsigned y, unsigned w, unsigned h);
/* Publish a centered status row on VBlank, without blocking I/O. */
void MenuProgressQueue(unsigned y, const char *text);
void MenuProgressCancel(void);
void MenuProgressVBlank(void);
unsigned MenuFrameCount(void);
void consoleClearTop(bool KeepTopSelected);

void PrintToTop(const char* Message, int data, bool clearScreen);

void DoFATerror(bool isFatel, bool isSDError);

void LoadTopScreen(bool showDebug);
void BootSplashInit(void);

#ifdef __cplusplus
}
#endif

#endif

