#ifndef NRIO_CART_PROBE_H
#define NRIO_CART_PROBE_H

#include "recovery_nand/recovery.h"

enum nrio_cart_probe_state {
    NRIO_CART_PROBE_DIRECT,
    NRIO_CART_PROBE_NO_ID,
    NRIO_CART_PROBE_UNSUPPORTED,
    NRIO_CART_PROBE_RETRY_READY,
    NRIO_CART_PROBE_RETRY_NO_ID,
    NRIO_CART_PROBE_RETRY_UNSTABLE,
    NRIO_CART_PROBE_FOREIGN,
    NRIO_CART_PROBE_ID_CHANGED,
};

enum nrio_probe_attempt { NRIO_PROBE_DIRECT, NRIO_PROBE_SHORT, NRIO_PROBE_STOCK, NRIO_PROBE_REPEAT, NRIO_PROBE_COUNT };
const char *nrio_cart_probe_attempt(enum nrio_probe_attempt attempt, uint32_t *id);

bool nrio_open_cart_view(enum nrio_raw_mode mode, struct nrio_raw_info *info);
void nrio_cart_probe_forget(void);
void nrio_cart_probe_note_foreign(void);
bool nrio_cart_probe_is_foreign(void);
bool nrio_cart_probe_used_stock_timing(void);
enum nrio_cart_probe_state nrio_cart_probe_result(uint32_t *id);

#endif
