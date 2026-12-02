#include "../ftl/state.h"
#include "bus.h"
#include "fifo.h"
#include "nand_ecc.h"

enum { FIFO_STALL_POLLS = 1 << 20, SECTOR_WORDS = 128 };

static inline __attribute__((always_inline)) bool fifo_ready(unsigned *remaining)
{
    for (;;) {
        const u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) return true;
        if (!(status & (u32)CARD_BUSY) || --*remaining == 0) {
            nrio_latch_bus_fault();
            return false;
        }
    }
}

/* Drain exactly one sector, then wait for the bus transaction to end. */
bool nrio_fifo_read(u32 *output)
{
    unsigned remaining = FIFO_STALL_POLLS;
    u32 *end = output + SECTOR_WORDS;
    do {
        if (!fifo_ready(&remaining)) return false;
        *output++ = REG_CARD_DATA_RD;
    } while (output != end);
    return nrio_wait_card_idle();
}

/* The command frame sends input[0]. Shift the remaining stream by one byte
 * using adjacent aligned words. The last FIFO word ends in an FF pad byte.
 * Every source word, including the one used for padding, is in bounds.
 */
typedef u32 SectorWord __attribute__((may_alias));

bool nrio_fifo_write(const u8 *input)
{
    unsigned remaining = FIFO_STALL_POLLS;
    if ((uintptr_t)input & 3u) {
        ++input;
        for (unsigned i = 0; i < SECTOR_WORDS - 1; ++i, input += 4) {
            if (!fifo_ready(&remaining)) return false;
            REG_CARD_DATA_RD = input[0] | ((u32)input[1] << 8) |
                               ((u32)input[2] << 16) | ((u32)input[3] << 24);
        }
        if (!fifo_ready(&remaining)) return false;
        REG_CARD_DATA_RD = input[0] | ((u32)input[1] << 8) |
                           ((u32)input[2] << 16) | 0xff000000u;
    } else {
        const SectorWord *word = (const SectorWord *)input;
        u32 previous = *word++;
        for (unsigned i = 0; i < SECTOR_WORDS - 1; ++i) {
            const u32 next = *word++;
            if (!fifo_ready(&remaining)) return false;
            REG_CARD_DATA_RD = (previous >> 8) | (next << 24);
            previous = next;
        }
        if (!fifo_ready(&remaining)) return false;
        REG_CARD_DATA_RD = (previous >> 8) | 0xff000000u;
    }
    return nrio_wait_card_idle();
}

/* Accumulate parity over the 512 data bytes, separately from FIFO framing. */
void nrio_fifo_ecc(const u8 *input, u8 *ecc)
{
    // The public sector callbacks bounce unaligned buffers before ECC I/O.
    const SectorWord *words = (const SectorWord *)input;
    u32 all = 0, bit0 = 0, bit1 = 0, bit2 = 0, row = 0;
    bool odd = false;
    for (unsigned i = 0; i < SECTOR_WORDS / 8; ++i, words += 8) {
        const u32 w0 = words[0], w1 = words[1], w2 = words[2], w3 = words[3];
        const u32 w4 = words[4], w5 = words[5], w6 = words[6], w7 = words[7];
        const u32 group = w0 ^ w1 ^ w2 ^ w3 ^ w4 ^ w5 ^ w6 ^ w7;
        bit0 ^= w1 ^ w3 ^ w5 ^ w7;
        bit1 ^= w2 ^ w3 ^ w6 ^ w7;
        bit2 ^= w4 ^ w5 ^ w6 ^ w7;
        all ^= group;
        if (odd_parity(group)) {
            row ^= i;
            odd = !odd;
        }
    }
    finish_ecc(ecc, all, bit0, bit1, bit2, row, odd);
}
