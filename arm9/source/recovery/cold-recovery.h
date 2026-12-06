#ifndef NRIO_COLD_RECOVERY_H
#define NRIO_COLD_RECOVERY_H

#include <stdio.h>
#include "recovery_nand/recovery.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Probe an already-inserted cart. This function never writes to NAND. */
struct nrio_cold_session {
    struct nrio_raw_info info;
    uint32_t pages;
};

/* Send the same diagnostic line to the top console and the SD report. */
struct nrio_cold_report {
    FILE *file;
    void (*display)(const char *line);
};
void nrio_cold_report_line(const struct nrio_cold_report *report, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* A successful check leaves the cart in its working NAND session. */
bool nrio_cold_recovery_check(const struct nrio_cold_report *report, struct nrio_cold_session *session);
/* Recheck the live session without resetting Slot-1 or restarting the ROM. */
bool nrio_cold_recovery_open_force(const struct nrio_cold_session *session,
                                  struct nrio_raw_info *info, const struct nrio_cold_report *report);
void nrio_cold_restore_block0(const char *root, const struct nrio_cold_session *session,
                              const struct nrio_cold_report *report);

#ifdef __cplusplus
}
#endif

#endif
