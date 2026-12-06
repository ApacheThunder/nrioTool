#include "cold-recovery.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cart/nrio_card.h"
#include "recovery_nand/recovery.h"
#include "cart/slot1-watch.h"

enum { RECORD_BYTES = 2048 + 64 };

void nrio_cold_report_line(const struct nrio_cold_report *report, const char *format, ...)
{
    if (!report) return;
    char line[128];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (report->display) report->display(line);
    if (report->file) {
        fputs(line, report->file);
        fputc('\n', report->file);
        fflush(report->file);
    }
}

static bool capture_id(const struct nrio_cold_report *report, struct nrio_raw_info *info, uint32_t *pages)
{
    if (!nrio_slot1_allowed()) return false;
    const bool started = nrio_recovery_startup();
    nrio_cold_report_line(report, "ID %08lX %s", (unsigned long)nrio_recovery_last_probe_id(),
             nrio_recovery_probe_stage());
    if (!started || !nrio_recovery_get_info(info)) return false;
    *pages = nrio_recovery_pages_per_block();
    return *pages == 64 || *pages == 128;
}

static bool check_readback(const struct nrio_cold_report *report, struct nrio_cold_session *session)
{
    struct nrio_raw_info first, second;
    uint32_t pages, repeated_pages;
    if (!capture_id(report, &first, &pages)) return false;
    if (!capture_id(report, &second, &repeated_pages) ||
        first.nand_id != second.nand_id || first.sectors != second.sectors ||
        pages != repeated_pages) {
        nrio_cold_report_line(report, "NAND ID or geometry unstable.");
        return false;
    }

    const size_t size = pages * RECORD_BYTES;
    uint8_t *data = malloc(size + RECORD_BYTES);
    if (!data) {
        nrio_cold_report_line(report, "Could not reserve read buffer.");
        return false;
    }
    uint8_t *again = data + size;
    struct nrio_raw_write_error error = {0};
    bool ok = read_block_snapshot(0, pages, data, &error);
    if (!ok) {
        nrio_cold_report_line(report, "Read 1 failed at page %lX", (unsigned long)error.page);
    } else {
        for (uint32_t page = 0; page < pages; ++page) {
            if (!nrio_slot1_allowed() || !read_block_snapshot(page, 1, again, &error)) {
                nrio_cold_report_line(report, "Read 2 failed at page %lX", (unsigned long)page);
                ok = false;
                break;
            }
            if (memcmp(again, data + page * RECORD_BYTES, RECORD_BYTES) != 0) {
                nrio_cold_report_line(report, "Block 0 differs at page %lX", (unsigned long)page);
                ok = false;
                break;
            }
        }
    }
    free(data);
    if (ok && nrio_slot1_allowed()) {
        nrio_cold_report_line(report, "Block 0 matched on both reads.");
        nrio_cold_report_line(report, "%lu pages, main and spare.", (unsigned long)pages);
        session->info = second;
        session->pages = pages;
        return true;
    }
    return false;
}

bool nrio_cold_recovery_check(const struct nrio_cold_report *report, struct nrio_cold_session *session)
{
    memset(session, 0, sizeof(*session));
    nrio_cold_report_line(report, "Cold NAND recovery test");
    nrio_cold_report_line(report, "Raw first, no ROM init.");
    nrio_recovery_shutdown();
    nrio_nand_setup_trace_clear();
    bool verified = check_readback(report, session);
    if (!verified && nrio_slot1_allowed()) {
        nrio_recovery_shutdown();
        nrio_cold_report_line(report, "Retry with stock timings.");
        bool foreign = false;
        const bool ready = nrio_prepare_nand_timing_retry(&foreign);
        struct nrio_nand_setup_trace trace;
        nrio_nand_setup_trace(&trace, true);
        if (trace.init_stage)
            nrio_cold_report_line(report, "%s (%02lX)", trace.init_stage, (unsigned long)trace.init_status);
        if (trace.setup_step)
            nrio_cold_report_line(report, "Setup step %u, word %08lX", trace.setup_step,
                     (unsigned long)trace.setup_word);
        if (ready) verified = check_readback(report, session);
        else if (foreign) nrio_cold_report_line(report, "Header is not an N-Card.");
    }
    if (!verified) nrio_recovery_shutdown();
    nrio_cold_report_line(report, verified ? "NAND access verified." : "NAND access not verified.");
    nrio_cold_report_line(report, "No NAND writes attempted.");
    return verified;
}

bool nrio_cold_recovery_open_force(const struct nrio_cold_session *session,
                                  struct nrio_raw_info *info, const struct nrio_cold_report *report)
{
    if (!session->pages) return false;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        uint32_t pages;
        const bool found = nrio_slot1_allowed() && nrio_recovery_startup() &&
                           nrio_recovery_get_info(info);
        pages = found ? nrio_recovery_pages_per_block() : 0;
        if (found)
            nrio_cold_report_line(report, "Restore ID %08lX, %lu pages.",
                                  (unsigned long)info->nand_id, (unsigned long)pages);
        if (!found || pages != session->pages ||
            info->nand_id != session->info.nand_id ||
            info->sectors != session->info.sectors) {
            nrio_recovery_shutdown();
            return false;
        }
    }
    return nrio_slot1_allowed() && nrio_recovery_select_mode(NRIO_RAW_SD_FORCE_BLOCK0) &&
           nrio_recovery_get_info(info);
}
