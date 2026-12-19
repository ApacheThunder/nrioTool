#include "diagnostics/nand-health.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned pages, misses, retries, failures;
static bool spare(void *ctx, uint32_t page, uint8_t *data)
{
    (void)ctx;
    if (page == pages && misses++ == 0) return false;
    if (page == 2*pages) return false;
    memset(data,255,64);
    return true;
}
static bool mainPage(void *ctx, uint32_t page, uint8_t *data)
{
    (void)ctx;
    (void)page;
    memset(data,255,2048);
    return true;
}
static void record(void *ctx, uint32_t address, enum nrio_health_area area, unsigned flags)
{
    (void)ctx;
    assert(area == NRIO_HEALTH_BOOT);
    if (flags == NRIO_HEALTH_IO) {
        assert(address == 2*pages*2048);
        ++failures;
    } else {
        assert(flags == NRIO_HEALTH_RETRIED && address == pages*2048);
        ++retries;
    }
}
static bool cancel(void *ctx, uint32_t done, uint32_t total)
{
    (void)ctx;
    assert(total > 4);
    return done < 4;
}
int main(void)
{
    struct nrio_health_report result;
    for (pages=64; pages<=128; pages*=2) {
        struct nrio_health_io io={NULL,spare,mainPage,record,NULL};
        misses=retries=failures=0;
        assert(nrio_scan_nand_health(&io,0x100000,pages,&result));
        assert(result.scanned==result.total && !result.cancelled);
        assert(result.io==1 && result.retried==1 && retries==1 && failures==1);
        assert(result.boot_issues==2 && !result.data_issues);
        io.progress=cancel;
        assert(nrio_scan_nand_health(&io,0x100000,pages,&result));
        assert(result.cancelled && result.scanned==4);
    }
    puts("PASS read-only health report, retry, failed read and cancel on 64/128-page NAND");
}
