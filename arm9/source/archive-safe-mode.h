#ifndef NRIO_ARCHIVE_SAFE_MODE_H
#define NRIO_ARCHIVE_SAFE_MODE_H

#include <stdint.h>

/* Name of a matching ARM9 sample, not a hardware ID or an install policy. */
const char *nrio_archive_safe_mode(uint32_t arm9_crc);

#endif
