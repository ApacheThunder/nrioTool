#include "cart-probe.h"
#include "nrio_card.h"

#include <string.h>

static enum nrio_cart_probe_state state;
static uint32_t last_id;
static bool stock_timing_used;

static struct {
    const char *stage;
    uint32_t id;
} attempts[NRIO_PROBE_COUNT];

const char *nrio_cart_probe_attempt(enum nrio_probe_attempt attempt, uint32_t *id)
{
    *id = attempts[attempt].id;
    return attempts[attempt].stage;
}

static bool probe(enum nrio_raw_mode mode, struct nrio_raw_info *info, enum nrio_probe_attempt attempt)
{
    const bool started = nrio_recovery_startup();
    last_id = nrio_recovery_last_probe_id();
    attempts[attempt].id = last_id;
    attempts[attempt].stage = nrio_recovery_probe_stage();
    return started && nrio_recovery_select_mode(mode) && nrio_recovery_get_info(info);
}

static bool has_id(void)
{
    return last_id != 0 && last_id != UINT32_MAX;
}

static enum nrio_cart_probe_state failed_retry(void)
{
    uint32_t reply = 0;
    for (unsigned i = 0; i < NRIO_PROBE_COUNT; ++i) {
        const uint32_t id = attempts[i].id;
        if (!id || id == UINT32_MAX) continue;
        if (reply && reply != id) return NRIO_CART_PROBE_ID_CHANGED;
        reply = id;
    }
    last_id = reply ? reply : last_id;
    return reply ? NRIO_CART_PROBE_UNSUPPORTED : NRIO_CART_PROBE_RETRY_NO_ID;
}

/* A completed transfer can still return garbage. Try the stock ROM timings
   after either a timeout or an unrecognized ID, without trusting that reply. */
static bool retry_probe(enum nrio_raw_mode mode, struct nrio_raw_info *info)
{
    bool foreign;
    if (nrio_prepare_nand_retry(&foreign)) {
        if (probe(mode, info, NRIO_PROBE_SHORT)) return true;
    } else if (foreign) {
        nrio_cart_probe_note_foreign();
        return false;
    }

    nrio_recovery_shutdown();
    if (nrio_prepare_nand_timing_retry(&foreign)) {
        stock_timing_used = true;
        return probe(mode, info, NRIO_PROBE_STOCK);
    }
    if (foreign) nrio_cart_probe_note_foreign();
    return false;
}

bool nrio_open_cart_view(enum nrio_raw_mode mode, struct nrio_raw_info *info)
{
    nrio_recovery_shutdown();
    stock_timing_used = false;
    memset(attempts, 0, sizeof(attempts));
    nrio_nand_setup_trace_clear();
    if (nrio_cart_probe_is_foreign()) return false;
    if (probe(mode, info, NRIO_PROBE_DIRECT)) {
        state = NRIO_CART_PROBE_DIRECT;
        return true;
    }
    state = has_id() ? NRIO_CART_PROBE_UNSUPPORTED : NRIO_CART_PROBE_NO_ID;
    // An explicit force restore can retry ASIC setup without reading the
    // damaged ROM. Require two matching supported NAND ID/geometry probes.
    if (mode == NRIO_RAW_SD_FORCE_BLOCK0) {
        if (retry_probe(mode, info)) {
            const struct nrio_raw_info first = *info;
            if (probe(mode, info, NRIO_PROBE_REPEAT) && info->nand_id == first.nand_id &&
                info->sectors == first.sectors && info->workspace_bytes == first.workspace_bytes) {
                state = NRIO_CART_PROBE_RETRY_READY;
                return true;
            }
            state = NRIO_CART_PROBE_ID_CHANGED;
            nrio_recovery_shutdown();
            return false;
        }
        if (!nrio_cart_probe_is_foreign())
            state = failed_retry();
        nrio_recovery_shutdown();
        return false;
    }
    /* A cart with no bootable ROM never reaches the normal post-ROM setup.
       Try those existing ASIC mode commands once, without loading an SRL.
       This retry is diagnostic only and does not open a writable view. */
    if (mode == NRIO_RAW_MAIN_READ || mode == NRIO_RAW_SPARE_READ) {
        if (retry_probe(mode, info)) {
            uint32_t first[128], second[128];
            if (nrio_recovery_read(0, 1, first) && nrio_recovery_read(0, 1, second) &&
                !memcmp(first, second, sizeof(first))) {
                state = NRIO_CART_PROBE_RETRY_READY;
                return true;
            }
            state = NRIO_CART_PROBE_RETRY_UNSTABLE;
        } else if (!nrio_cart_probe_is_foreign()) {
            state = failed_retry();
        }
    }
    nrio_recovery_shutdown();
    return false;
}

void nrio_cart_probe_forget(void)
{
    state = NRIO_CART_PROBE_NO_ID;
    last_id = 0;
    stock_timing_used = false;
}

void nrio_cart_probe_note_foreign(void)
{
    state = NRIO_CART_PROBE_FOREIGN;
    last_id = 0;
    stock_timing_used = false;
}

bool nrio_cart_probe_is_foreign(void)
{
    return state == NRIO_CART_PROBE_FOREIGN;
}

enum nrio_cart_probe_state nrio_cart_probe_result(uint32_t *id)
{
    *id = last_id;
    return state;
}

bool nrio_cart_probe_used_stock_timing(void)
{
    return stock_timing_used;
}
