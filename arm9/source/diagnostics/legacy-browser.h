#pragma once
#include <stdbool.h>
#include <stdint.h>

// The browser and filesystem checker use this volume one at a time.
const char *nrio_legacy_mount(void);
void nrio_legacy_unmount(void);
bool nrio_legacy_used_one_fat(void);

bool nrio_legacy_sector(uint32_t sector, uint8_t *data);
uint32_t nrio_legacy_sectors(void);
