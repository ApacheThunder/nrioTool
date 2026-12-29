#pragma once
#include <stdbool.h>

// Returns a tab caption on success. Only the File Browser owns this volume.
const char *nrio_legacy_mount(void);
void nrio_legacy_unmount(void);
bool nrio_legacy_used_one_fat(void);
