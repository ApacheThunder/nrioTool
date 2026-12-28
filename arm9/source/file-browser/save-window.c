#include "save-export.h"
#include "cart/cart-probe.h"
#include <nds.h>
#include "cart/slot1-watch.h"
#include "cart/cart-dldi.h"
#include "../../nrio-driver/card/bus.h"
#include "../../nrio-driver/ftl/state.h"

static bool command(u8 opcode, u32 address, u32 timing, u8 *out)
{
    if (!nrio_slot1_allowed() || !nrio_wait_card_idle()) return false;
    if (opcode == 0xc1) REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = opcode;
    for (unsigned i = 0; i < 4; ++i) REG_CARD_COMMAND[i + 1] = address >> (24 - i * 8);
    for (unsigned i = 5; i < 8; ++i) REG_CARD_COMMAND[i] = 0;
    REG_ROMCTRL = timing;
    for (unsigned i = 0; i < (out ? 128u : 1u); ++i) {
        if (!nrio_wait_card_data()) return false;
        const u32 word = REG_CARD_DATA_RD;
        if (out) {
            out[2*i] = word;
            out[2*i + 1] = word >> 16;
        }
    }
    return nrio_wait_card_idle();
}

static bool read_window(uint8_t *out)
{
    if (!nrio_slot1_allowed()) return false;
    const u16 owner = REG_EXMEMCNT;
    sysSetCardOwner(BUS_OWNER_ARM9);
    // Stock XMenu's standard SRAM read at 0200ADD8. No SRAM writes.
    bool ok = command(0xc1, 0x0b6b0000, 0xaf000000, NULL) &&
              command(0xc1, 0x0c200000, 0xaf000000, NULL) &&
              command(0xc1, 0x0d000000, 0xaf000000, NULL);
    for (unsigned offset = 0; ok && offset < NRIO_SAVE_WINDOW; offset += 256)
        ok = command(0, 0x08000000 + offset * 2, 0xa9180000, out + offset);
    bool closed = command(0xc1, 0x0d210000, 0xaf000000, NULL);
    // The card was taken out of NAND addressing between filesystem reads.
    nrio_cached_logical_page = ~0u;
    REG_EXMEMCNT = owner;
    return closed && ok;
}

bool nrio_read_save_window(uint8_t *out)
{
    return nrioTool_mounted_cart_sectors() && read_window(out);
}

bool nrio_read_raw_window(uint8_t *out)
{
    struct nrio_raw_info info;
    if (!nrio_slot1_allowed() || nrioTool_mounted_cart_sectors() || !nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info))
        return false;
    bool ok = info.nand_id && info.nand_id != UINT32_MAX && read_window(out);
    nrio_recovery_shutdown();
    return ok;
}
