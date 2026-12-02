#ifndef NRIO_FORWARDER_AUTOBOOT_H
#define NRIO_FORWARDER_AUTOBOOT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A successful handoff does not return. Otherwise show the file browser. */
void nrio_autoboot_launch(bool skip_boot);

#ifdef __cplusplus
}
#endif
#endif
