#ifndef NRIO_FILE_BROWSER_H
#define NRIO_FILE_BROWSER_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void nrio_backup_browser(void);
void nrio_file_browser(bool sd, bool slot2, bool slot1_fat);
#ifdef __cplusplus
}
#endif
#endif
