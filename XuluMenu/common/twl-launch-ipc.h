#ifndef XULU_TWL_LAUNCH_IPC_H
#define XULU_TWL_LAUNCH_IPC_H

#include <stdint.h>

// DSi launch mailbox in shared main RAM, above the ARM9 heap
// (which ends at 0x02380000) and below the boot headers and reset stubs.
enum {
    XULU_TWL_LAYOUT_ADDR = 0x023fc000,
    XULU_TWL_LAYOUT_REQUEST = 0x54574c4d,
    XULU_TWL_LAYOUT_READY = 0x4d4b4237,
    XULU_TWL_HANDOFF_PREPARE = 0x54575052,
    XULU_TWL_HANDOFF_READY = 0x54575244,
    XULU_TWL_HANDOFF_BAD_VRAM = 0x54574552,
    XULU_TWL_CARD_INIT_REQUEST = 0x54574349,
    XULU_TWL_CARD_INIT_DONE = 0x54574344,
    XULU_TWL_HANDOFF_RELEASE = 0x5457474f,
    XULU_TWL_LOADER_ENTRY = 0x06020000,
};

struct xulu_twl_layout_mailbox {
    uint32_t request, ready;
    uint32_t mbk[3];
    uint32_t scfg_ext, dsi_mode, reserved;
};

#define XULU_TWL_LAYOUT ((volatile struct xulu_twl_layout_mailbox *)XULU_TWL_LAYOUT_ADDR)

#endif
