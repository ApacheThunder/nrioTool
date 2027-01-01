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
// Draw a review or progress page using the shared indexed canvas.
// The caller owns key handling and restores overlays on every exit.
void OperationPage(bool upper, const char *title, const char *body,
                   const char *prompt, const char *cancel);
void DrawPicker(const char *title, const char *const *names, unsigned count,
                unsigned first, unsigned selected, bool exits);
void WorkspaceBegin(void);
void DrawStartupStatus(bool autoBoot);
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
void WorkspaceInput(const char *text,unsigned cursor);
/* Publish progress at most once per frame without waiting on I/O. */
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

