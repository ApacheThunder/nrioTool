#ifndef NRIO_RECOVERY_UI_H
#define NRIO_RECOVERY_UI_H
#include <stdbool.h>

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
    NRIO_FOLLOWUP_GUIDE,
    NRIO_FOLLOWUP_READY,
    NRIO_FOLLOWUP_MANUAL,
    NRIO_FOLLOWUP_VERIFIED,
    NRIO_FOLLOWUP_REVIEWED,
};

enum { NRIO_DISK_REVIEW = 20, NRIO_DISK_INSTALL = 21, NRIO_DISK_LINKER = 22 };
struct nrio_disk_review {
    unsigned id, sectors, pages, boot, map, image, target;
    bool valid, missing;
};
enum nrio_recovery_followup nrio_manual_disk(const char *root, struct nrio_disk_review *review,
                                            bool preview, bool missing);
enum nrio_recovery_followup nrio_guided_recovery(int action, const char *root);
enum nrio_recovery_followup nrioTool_sd_recovery(int action, const char *root);

#ifdef __cplusplus
}
#endif
#endif
