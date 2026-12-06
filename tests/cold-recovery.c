#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "recovery/cold-recovery.h"
#include "cart/nrio_card.h"
#include "recovery_nand/recovery.h"

enum { DIRECT, STOCK, BAD_ID, SPARE_CHANGED, REMOVED };
static unsigned scenario, probes, setups, reads, force_modes;
static bool inserted;
static char display_log[1024];

static void capture_display(const char *line)
{
    size_t used = strlen(display_log);
    assert(used + strlen(line) + 1 < sizeof(display_log));
    sprintf(display_log + used, "%s\n", line);
}

bool nrio_slot1_allowed(void) { return inserted; }
bool nrio_recovery_startup(void)
{
    ++probes;
    return scenario != STOCK || setups;
}
void nrio_recovery_shutdown(void) {}
bool nrio_recovery_select_mode(enum nrio_raw_mode mode)
{
    assert(mode == NRIO_RAW_SD_FORCE_BLOCK0 && inserted);
    ++force_modes;
    return true;
}
uint32_t nrio_recovery_last_probe_id(void)
{
    if (scenario == STOCK && !setups) return 0x3d3520ff;
    return scenario == BAD_ID && probes % 2 == 0 ? 0x2514d3ec : 0x2555d5ec;
}
const char *nrio_recovery_probe_stage(void) { return "ID reply"; }
bool nrio_recovery_get_info(struct nrio_raw_info *info)
{
    *info = (struct nrio_raw_info){ 1024, 0, nrio_recovery_last_probe_id() };
    return true;
}
uint32_t nrio_recovery_pages_per_block(void) { return 64; }
void nrio_nand_setup_trace_clear(void) {}
bool nrio_prepare_nand_timing_retry(bool *foreign)
{
    ++setups;
    *foreign = false;
    return scenario == STOCK;
}
void nrio_nand_setup_trace(struct nrio_nand_setup_trace *trace, bool stock)
{
    assert(stock);
    *trace = (struct nrio_nand_setup_trace){ "data mode ready", 0, 0x10830000, 5 };
}
bool read_block_snapshot(uint32_t page, uint32_t pages, uint8_t *records,
                         struct nrio_raw_write_error *error)
{
    assert(probes >= 2 && inserted);
    (void)error;
    ++reads;
    for (uint32_t n = 0; n < pages; ++n)
        memset(records + n * 2112, page + n, 2112);
    if (scenario == SPARE_CHANGED && pages == 1 && page == 4)
        records[2048] ^= 1;
    if (scenario == REMOVED && reads == 1) inserted = false;
    return true;
}

int main(void)
{
    for (scenario = DIRECT; scenario <= REMOVED; ++scenario) {
        inserted = true;
        probes = setups = reads = force_modes = 0;
        FILE *out = tmpfile();
        assert(out);
        display_log[0] = 0;
        const struct nrio_cold_report report = {out, capture_display};
        struct nrio_cold_session session;
        struct nrio_raw_info info;
        const bool verified = nrio_cold_recovery_check(&report, &session);
        assert(force_modes == 0);
        if (scenario == DIRECT || scenario == STOCK) {
            assert(verified && session.pages == 64);
            unsigned old_probes = probes;
            assert(nrio_cold_recovery_open_force(&session, &info, &report));
            assert(probes == old_probes + 2 && force_modes == 1);
            assert(info.nand_id == 0x2555d5ec);

            // No restart and no write mode if current hardware changed.
            unsigned current = scenario;
            scenario = BAD_ID;
            assert(!nrio_cold_recovery_open_force(&session, &info, &report));
            scenario = current;
            inserted = false;
            assert(!nrio_cold_recovery_open_force(&session, &info, &report));
            assert(force_modes == 1);
        } else {
            assert(!verified && !session.pages);
            assert(!nrio_cold_recovery_open_force(&session, &info, &report));
            assert(force_modes == 0);
        }
        rewind(out);
        char log[1024];
        log[fread(log, 1, sizeof(log) - 1, out)] = 0;
        fclose(out);
        assert(strcmp(log, display_log) == 0);
        assert(strstr(log, "No NAND writes attempted."));
        if (scenario == DIRECT || scenario == STOCK) {
            assert(strstr(log, "NAND access verified."));
            assert(reads == 65);
            assert(setups == (scenario == STOCK));
        } else {
            assert(strstr(log, "NAND access not verified."));
            if (scenario == BAD_ID) assert(!reads);
            if (scenario == SPARE_CHANGED) assert(strstr(log, "differs at page 4"));
            if (scenario == REMOVED) assert(reads == 1 && !setups);
        }
    }
    puts("Cold recovery tests passed.");
}
