#ifndef NRIO_FIFO_H
#define NRIO_FIFO_H

#include "../nrio.h"

bool nrio_fifo_read(u32 *output);
bool nrio_fifo_write(const u8 *input);
void nrio_fifo_ecc(const u8 *input, u8 *ecc);

#endif
