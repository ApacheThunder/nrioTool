#include "../ftl/state.h"
#include "bus.h"
#include "fifo.h"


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

// Keep command timing unchanged. ARM shifted operands reduce work in the
// parity calculation that runs on every 512-byte sector of a cold scan.
#ifdef ARM9
#pragma GCC push_options
#pragma GCC target("arm")
#pragma GCC optimize("O3")
#endif
#include "nand_ecc.h"

/* Accumulate parity over the 512 data bytes, separately from FIFO framing. */
void nrio_fifo_ecc(const u8 *input, u8 *ecc)
{
    // The public sector callbacks bounce unaligned buffers before ECC I/O.
#ifdef XULU_BRIDGE
    nrio_calculate_sector_ecc((const SectorWord *)input, ecc);
#else
    // XOR is linear, so fold the four row parity masks once per sector
    // instead of computing a parity and conditional update for every row.
    // Each group of eight words contributes to the masks for its row bits.
    const SectorWord *words = (const SectorWord *)input;
    u32 all = 0, bit0 = 0, bit1 = 0, bit2 = 0;
    u32 row0 = 0, row1 = 0, row2 = 0, row3 = 0;
#ifdef ARM9
#pragma GCC unroll 16
#endif
    for (unsigned i = 0; i < 16; ++i) {
        const SectorWord *w = words + i * 8;
        const u32 a = w[0] ^ w[1], b = w[2] ^ w[3];
        const u32 c = w[4] ^ w[5], d = w[6] ^ w[7];
        const u32 high = c ^ d, group = (a ^ b) ^ high;
        bit0 ^= (w[1] ^ w[3]) ^ (w[5] ^ w[7]);
        bit1 ^= b ^ d;
        bit2 ^= high;
        all ^= group;
        if (i & 1) row0 ^= group;
        if (i & 2) row1 ^= group;
        if (i & 4) row2 ^= group;
        if (i & 8) row3 ^= group;
    }
    const u32 row = odd_parity(row0) | (odd_parity(row1) << 1) |
                    (odd_parity(row2) << 2) | (odd_parity(row3) << 3);
    finish_ecc(ecc, all, bit0, bit1, bit2, row, odd_parity(all));
#endif
}
#ifdef ARM9
#pragma GCC pop_options
#endif
