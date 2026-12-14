#ifndef NRIO_FTL_H
#define NRIO_FTL_H

#include "../nrio.h"

/* Logical I/O offsets and lengths are in bytes and must be sector-aligned. */
bool nrio_ftl_init(u32 mode);
void nrio_ftl_read(u32 offset, u32 buffer_address, u32 length);
bool nrio_ftl_write(u32 offset, const void *input, u32 length);
u32 nrio_flush_block(void);

#endif
