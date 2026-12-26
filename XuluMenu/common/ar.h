#pragma once
#include <stdint.h>
// DS runtime below the handoff mailbox. DSi reserves a separate page above its save worker.
#define AR_TWL_BASE 0x02fd6000u
#define AR_BASE 0x023fb000u
#define AR_STAGE 0x06038000u
#define AR_OFFSET 0x800u
#define AR_LINES 128
struct ar_line { uint32_t op, value; };
struct ar_list {
    uint32_t original, site, count;
    struct ar_line line[AR_LINES];
};
#ifdef __cplusplus
extern "C" {
#endif
extern struct ar_list ar_selected;
extern uint32_t ar_native;
#ifdef __cplusplus
}
#endif
