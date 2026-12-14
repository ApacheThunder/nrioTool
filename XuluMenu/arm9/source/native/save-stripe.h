#ifndef XULU_SAVE_STRIPE_H
#define XULU_SAVE_STRIPE_H

#include <stdbool.h>
#include <stdint.h>

/* Caller already owns Slot-1 and has opened the SRAM window. */
bool xulu_card_write_sram_stripe(const uint8_t first[8], const uint8_t rest[8],
                                const uint32_t fifo[128], uint32_t *reply);

#endif
