#ifndef XMENU_SAVE_H
#define XMENU_SAVE_H

#include <nds/card.h>
#include <nds/memory.h>

/* The stock uDisk 1.45 command transfers one reply word. Bound polling
   so an absent or unresponsive cart cannot stall the chainloader. */
static bool xmenuSaveCommand(u8 selector, u8 value)
{
    unsigned timeout = 0x10000;
    while (REG_ROMCTRL & CARD_BUSY) {
        if (!--timeout) return false;
    }

    REG_AUXSPICNTH = CARD_CR1_ENABLE | CARD_CR1_IRQ;
    REG_CARD_COMMAND[0] = 0xc1;
    REG_CARD_COMMAND[1] = selector;
    REG_CARD_COMMAND[2] = value;
    for (unsigned i = 3; i < 8; ++i)
        REG_CARD_COMMAND[i] = 0;
    REG_ROMCTRL = 0xaf000000u;
    timeout = 0x10000;
    bool reply = false;
    while (timeout--) {
        u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) {
            (void)REG_CARD_DATA_RD;
            reply = true;
        }
        if (!(status & CARD_BUSY)) return reply;
    }
    return false;
}

static void prepareXMenuHandoff(u16 headerCrc, bool fromNrio)
{
    switch (headerCrc) {
        case 0xF63D:
        case 0x0695:
        case 0xE4C4:
        case 0x918C:
            break;
        default:
            return;
    }

    /* Same initial 64/512 Kbit EEPROM setting as stock uDisk's XMenu
       route. XMenu still chooses a save type when it launches a game.
       This does not write a NAND map or change any save data. */
    if (fromNrio && (REG_EXMEMSTAT & ARM7_OWNS_CARD) &&
        xmenuSaveCommand(0x0b, 0x6b))
        xmenuSaveCommand(0x0c, 0x20);

    *(vu8 *)0x02FFFF70 = 0x91;
}

#endif
