#ifndef XULU_SAVE_TRANSPORT_H
#define XULU_SAVE_TRANSPORT_H

#include <stdbool.h>
#include <stdint.h>

enum { XULU_STOCK_SRAM_BYTES = 0x40000 };
enum xulu_sram_operation { XULU_SRAM_REPLY, XULU_SRAM_READ, XULU_SRAM_WRITE };

struct xulu_sram_bus {
    void *context;
    // The adapter must complete the exact transfer, or time out. Read and
    // write values are FIFO words, not an array of packed save bytes.
    bool (*transfer)(void *, enum xulu_sram_operation, const uint8_t frame[8],
                     uint32_t timing, uint32_t *words, unsigned count);
    // Optional device fast path. Send both halves of a stripe as one
    // transaction, consuming the 87 reply before starting 7E.
    bool (*write_stripe)(void *, const uint8_t first[8], const uint8_t rest[8],
                         const uint32_t fifo[128]);
};

bool xulu_sram_read(const struct xulu_sram_bus *, uint8_t *data);
bool xulu_sram_write(const struct xulu_sram_bus *,
                     const uint8_t *data);
struct xulu_sram_sample {
    uint32_t offset, fifo_word;
    uint8_t expected, observed;
    bool valid;
};

bool xulu_sram_retry_changed(const struct xulu_sram_bus *, const uint8_t *data,
                             const uint8_t *current, struct xulu_sram_sample *sample);
bool xulu_sram_select_standard_eeprom(const struct xulu_sram_bus *);

#endif
