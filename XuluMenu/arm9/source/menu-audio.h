#pragma once
#ifdef __cplusplus
extern "C" {
#endif
enum MenuCue { MENU_BOOT, MENU_SELECT, MENU_BACK, MENU_LAUNCH, MENU_ERROR };
void menuVolume(unsigned level);
void menuCue(enum MenuCue cue);
#ifdef __cplusplus
}
#endif
