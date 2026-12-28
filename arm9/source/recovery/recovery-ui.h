#ifndef NRIO_RECOVERY_UI_H
#define NRIO_RECOVERY_UI_H

#ifdef __cplusplus
extern "C" {
#endif

enum nrio_recovery_followup {
    NRIO_FOLLOWUP_NONE,
    NRIO_FOLLOWUP_CONVERT,
    NRIO_FOLLOWUP_FINALIZE,
    NRIO_FOLLOWUP_FORMAT,
    NRIO_FOLLOWUP_MENU_FILES,
    NRIO_FOLLOWUP_PADDING,
};

enum { NRIO_DISK_REVIEW = 20, NRIO_DISK_INSTALL = 21, NRIO_DISK_LINKER = 22 };
enum nrio_recovery_followup nrioTool_sd_recovery(int action, const char *root);

#ifdef __cplusplus
}
#endif
#endif
