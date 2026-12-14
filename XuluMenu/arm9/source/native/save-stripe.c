#include "save-stripe.h"
#include <nds.h>

enum { POLL_BUDGET = 1 << 20 };

static inline __attribute__((always_inline)) void command(const u8 frame[8])
{
    for (unsigned i = 0; i < 8; ++i) REG_CARD_COMMAND[i] = frame[i];
}

static inline __attribute__((always_inline)) bool idle(void)
{
    for (unsigned i = 0; i < POLL_BUDGET; ++i) {
        if (!(REG_ROMCTRL & (u32)CARD_BUSY)) return true;
    }
    return false;
}

static inline __attribute__((always_inline)) bool data_ready(void)
{
    for (unsigned i = 0; i < POLL_BUDGET; ++i) {
        const u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) return true;
        if (!(status & (u32)CARD_BUSY)) return false;
    }
    return false;
}

/* Match XMenu ARM9 at 0x0200ACAC–0x0200ACF0. Start setting up 7E
   immediately after reading the 87 reply, without returning through
   the generic driver or rewriting AUXSPI. Keep a bounded idle wait
   before the second start in case the prior transfer is still busy. */
__attribute__((target("arm")))
bool xulu_card_write_sram_stripe(const u8 first[8], const u8 rest[8],
                                const u32 fifo[128], u32 *reply)
{
    if (!idle()) return false;
    command(first);
    REG_ROMCTRL = 0xaf000000;
    if (!data_ready()) return false;
    const u32 first_reply = REG_CARD_DATA_RD;

    command(rest);
    if (!idle()) return false;
    REG_ROMCTRL = 0xe9000000;
    for (unsigned i = 0; i < 128; ++i) {
        if (!data_ready()) return false;
        REG_CARD_DATA_RD = fifo[i];
    }
    if (!idle()) return false;
    *reply = first_reply;
    return true;
}
