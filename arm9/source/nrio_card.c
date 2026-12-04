#include <nds.h>
#include <nds/card.h>

#include "nrio_card.h"
#include "slot1-watch.h"
#include "read_card.h"

enum { TRANSFER_POLL_LIMIT = 2000000 };

static struct nrio_nand_setup_trace setup_trace[2];
static unsigned setup_step;

void nrio_nand_setup_trace(struct nrio_nand_setup_trace *trace, bool stock)
{
    *trace = setup_trace[stock];
}

void nrio_nand_setup_trace_clear(void)
{
    setup_trace[0] = (struct nrio_nand_setup_trace){0};
    setup_trace[1] = (struct nrio_nand_setup_trace){0};
}


static bool wait_for_idle(void)
{
    for (unsigned attempt = 0; attempt < TRANSFER_POLL_LIMIT; ++attempt) {
        if (!(REG_ROMCTRL & (u32)CARD_BUSY)) return true;
    }
    return false;
}

static bool send_setup_command(u8 command, u32 address, u32 flags)
{
    if (!nrio_slot1_allowed() || !wait_for_idle() || !nrio_slot1_allowed()) return false;
    const u8 frame[8] = {0, 0, 0, (u8)address, (u8)(address >> 8),
                         (u8)(address >> 16), (u8)(address >> 24), command};
    cardWriteCommand(frame);
    REG_ROMCTRL = flags | CARD_ACTIVATE;

    bool received_word = false;
    for (unsigned idle = 0; idle < TRANSFER_POLL_LIMIT; ++idle) {
        const u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) {
            (void)REG_CARD_DATA_RD;
            if (received_word) return false;
            received_word = true;
            idle = 0;
        } else if (!(status & (u32)CARD_BUSY)) {
            return true;
        }
    }
    return false;
}

static bool setup_card(u32 card_type, bool omit_final)
{
    setup_step = 1;

    const u32 probe_flags = CARD_nRESET | CARD_BLK_SIZE(7) | CARD_SEC_CMD |
                            BIT(20) | BIT(19) | BIT(14) | BIT(13);
    const u32 mode_flags = CARD_nRESET | CARD_BLK_SIZE(7) | BIT(17);
    // Setup response data is unused. Some boards may complete without a word.
    if (!send_setup_command(0x66, 0, probe_flags)) return false;
    setup_step = 2;
    if (!send_setup_command(0xc1, 0x0d210000, mode_flags)) return false;
    setup_step = 3;
    if (!send_setup_command(0xc1, 0x0fb00000, mode_flags)) return false;
    setup_step = 4;
    if (!omit_final && !send_setup_command(0xc1, card_type, mode_flags)) return false;
    setup_step = 5;
    return true;
}


bool InitCartNandReadMode(u32 card_type)
{
    if (!card_type || card_type == UINT32_MAX) card_type = 0x10830000;
    return setup_card(card_type, false);
}

bool nrio_prepare_nand_retry(bool *foreign_cart)
{
    u32 type;
    const u32 status = cardInitNCardHeader(&type);
    setup_trace[false].init_stage = cardInitLastStage();
    setup_trace[false].init_status = status;
    *foreign_cart = status == CARD_INIT_NOT_NCARD;
    if (*foreign_cart || !nrio_slot1_allowed()) return false;
    // A cart with no usable boot header may still answer a raw NAND ID.
    // Allow the ID probe even when an ASIC setup command gets no reply.
    InitCartNandReadMode(type);
    setup_trace[false].setup_word = type && type != UINT32_MAX ? type : 0x10830000;
    setup_trace[false].setup_step = setup_step;
    return nrio_slot1_allowed();
}

bool nrio_prepare_nand_timing_retry(bool *foreign_cart)
{
    u32 type;
    const u32 status = cardInitNCardRecoveryTiming(&type);
    setup_trace[true].init_stage = cardInitLastStage();
    setup_trace[true].init_status = status;
    *foreign_cart = status == CARD_INIT_NOT_NCARD;
    if (status || !nrio_slot1_allowed()) return false;
    InitCartNandReadMode(type);
    setup_trace[true].setup_word = type && type != UINT32_MAX ? type : 0x10830000;
    setup_trace[true].setup_step = setup_step;
    return nrio_slot1_allowed();
}

bool nrio_cart_setup_diagnostic(u32 card_type, bool omit_final)
{
    return (card_type == 0x10830000 || card_type == 0x10430000) &&
           setup_card(card_type, omit_final);
}
