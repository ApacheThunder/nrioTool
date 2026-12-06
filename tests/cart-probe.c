#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "cart/cart-probe.h"
#include "cart/nrio_card.h"

static uint32_t ids[4];
static bool accepts[4], stable, readable, foreign_cart, retry_allowed, change_geometry;
static bool timing_allowed;
static unsigned starts, setup_calls, timing_calls, reads, shutdowns;
static enum nrio_raw_mode selected;

bool nrio_recovery_startup(void)
{
    assert(starts < 4);
    return accepts[starts++];
}
void nrio_nand_setup_trace_clear(void) {}
const char *nrio_recovery_probe_stage(void) { return "ID reply"; }

uint32_t nrio_recovery_last_probe_id(void)
{
    return ids[starts - 1];
}
void nrio_recovery_shutdown(void)
{
    ++shutdowns;
}
bool nrio_recovery_select_mode(enum nrio_raw_mode mode)
{
    selected = mode;
    return true;
}
bool nrio_recovery_get_info(struct nrio_raw_info *info)
{
    info->nand_id = ids[starts - 1];
    info->sectors = (change_geometry && starts == 3) ? 2048 : 1024;
    info->workspace_bytes = 128 * 2112;
    return true;
}
bool nrio_recovery_read(uint32_t sector, uint32_t count, void *data)
{
    assert(selected == NRIO_RAW_MAIN_READ || selected == NRIO_RAW_SPARE_READ);
    assert(sector == 0 && count == 1);
    ++reads;
    memset(data, stable ? 0xff : (int)reads, 512);
    return readable;
}
bool nrio_prepare_nand_retry(bool *foreign)
{
    *foreign = foreign_cart;
    ++setup_calls;
    return retry_allowed && !foreign_cart;
}

bool nrio_prepare_nand_timing_retry(bool *foreign)
{
    *foreign = false;
    ++timing_calls;
    return timing_allowed;
}

static void reset(bool direct, uint32_t first, bool second, uint32_t next)
{
    accepts[0] = direct;
    accepts[1] = second;
    ids[0] = first;
    ids[1] = next;
    ids[2] = next;
    accepts[2] = second;
    ids[3] = next;
    accepts[3] = second;
    timing_allowed = false;
    stable = readable = retry_allowed = true;
    foreign_cart = change_geometry = false;
    nrio_cart_probe_forget();
    starts = setup_calls = timing_calls = reads = shutdowns = 0;
}

int main(void)
{
    const uint32_t known = 0x2555d5ec, unknown = 0x12345678;
    struct nrio_raw_info info;
    uint32_t id;

    reset(true, known, false, 0);
    assert(nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info) && info.nand_id == known);
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_DIRECT && id == known);
    assert(starts == 1 && !setup_calls && !reads);
    reset(false, unknown, true, known);
    assert(nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_READY && id == known);
    assert(starts == 2 && setup_calls == 1 && reads == 2);

    // Apache's logs returned different nonempty words ending in FF.
    reset(false, 0x3d3520ff, false, 0xba197cff);
    ids[2] = 0xed1f58ff;
    timing_allowed = true;
    assert(!nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_ID_CHANGED);
    assert(starts == 3 && setup_calls == 1 && timing_calls == 1 && !reads);

    reset(false, unknown, false, unknown);
    timing_allowed = true;
    assert(!nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_UNSUPPORTED && id == unknown);
    assert(starts == 3 && !reads);

    reset(false, 0, true, known);
    assert(!nrio_open_cart_view(NRIO_RAW_SD_BLOCK0_RESTORE, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_NO_ID);
    assert(starts == 1 && !setup_calls && !reads);

    reset(false, UINT32_MAX, true, known);
    assert(nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info) && info.nand_id == known);
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_READY && id == known);
    assert(starts == 2 && setup_calls == 1 && reads == 2);
    assert(!nrio_cart_probe_used_stock_timing());
    reset(false, 0, true, known);
    assert(nrio_open_cart_view(NRIO_RAW_SPARE_READ, &info) && selected == NRIO_RAW_SPARE_READ);

    reset(false, 0, true, known);
    stable = false;
    assert(!nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_UNSTABLE && id == known);
    assert(reads == 2 && shutdowns == 2);
    reset(false, 0, true, known);
    readable = false;
    assert(!nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_UNSTABLE && id == known);
    assert(reads == 1 && shutdowns == 2);
    reset(false, 0, false, UINT32_MAX);
    assert(!nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_NO_ID && id == UINT32_MAX);
    assert(starts == 2 && setup_calls == 1 && timing_calls == 1 && !reads);

    reset(false, 0, true, known);
    accepts[1] = false;
    ids[1] = 0;
    timing_allowed = true;
    assert(nrio_open_cart_view(NRIO_RAW_MAIN_READ, &info));
    assert(starts == 3 && timing_calls == 1 && reads == 2);
    assert(nrio_cart_probe_used_stock_timing());
    assert(nrio_cart_probe_attempt(NRIO_PROBE_STOCK, &id) && id == known);
    assert(nrio_cart_probe_attempt(NRIO_PROBE_SHORT, &id) && id == 0);

    reset(false, 0, true, known);
    accepts[1] = false;
    ids[1] = 0;
    timing_allowed = true;
    assert(nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(starts == 4 && timing_calls == 1 && !reads);
    assert(nrio_cart_probe_used_stock_timing());

    reset(false, 0, true, known);
    accepts[1] = false;
    ids[0] = 0x3d3520ff;
    ids[1] = 0xba197cff;
    timing_allowed = true;
    assert(nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_READY && id == known);
    assert(starts == 4 && timing_calls == 1 && !reads);
    reset(false, 0, true, known);
    assert(nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(info.nand_id == known && starts == 3 && setup_calls == 1 && !reads);

    reset(false, 0, true, known);
    ids[2] = unknown;
    assert(!nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_ID_CHANGED);
    assert(starts == 3 && shutdowns == 2 && !reads);

    reset(false, 0, true, known);
    change_geometry = true;
    assert(!nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(starts == 3 && shutdowns == 2 && !reads);

    reset(true, known, true, known);
    nrio_cart_probe_note_foreign();
    assert(!nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_FOREIGN && !starts && !setup_calls);

    reset(false, 0, true, known);
    foreign_cart = true;
    assert(!nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_FOREIGN && starts == 1 && setup_calls == 1);

    reset(false, 0, true, known);
    retry_allowed = false;
    assert(!nrio_open_cart_view(NRIO_RAW_SD_FORCE_BLOCK0, &info));
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_RETRY_NO_ID && starts == 1 && timing_calls == 1);

    nrio_cart_probe_forget();
    assert(nrio_cart_probe_result(&id) == NRIO_CART_PROBE_NO_ID && id == 0);
    puts("Cart probe policy tests passed");
}
