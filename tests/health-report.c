#include "diagnostics/nand-health.h"
#include <assert.h>
#include "udisk/updater.h"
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
static unsigned visits, expected, reports;
static bool watched_spare(void *ctx, uint32_t page, uint8_t *data)
{
    (void)ctx;
    memset(data,255,64);
    if (page/pages == 100) {
        unsigned pass = visits++ / pages;
        if (page%pages == 19 && (!pass || expected)) data[0]=0;
        if (page%pages == 21 && pass) data[0]=0;
    }
    return true;
}
static void observed(void *ctx, uint32_t address, unsigned flags)
{
    (void)ctx;
    assert(address==100*pages*2048 && flags==expected);
    ++reports;
}
static bool parse(struct nrio_watch *w, unsigned id, unsigned address)
{
    FILE *f=tmpfile();
    assert(f);
    fprintf(f,"%08X\n%08X\n%08X\n00000001\n%08X\n",id,pages,0x100000/(pages*4),address);
    rewind(f);
    bool ok=nrio_read_watch(f,1,0x100000,pages,w);
    fclose(f);
    return ok;
}
static void watch_test(void)
{
    struct nrio_watch w;
    unsigned addr=100*pages*2048;
    assert(!parse(&w,2,addr) && !w.count);
    assert(!parse(&w,1,addr+1) && !w.count);
    assert(!parse(&w,1,0) && !w.count);
    assert(!parse(&w,1,0x20000000) && !w.count);
    assert(parse(&w,1,addr) && w.count==1);
    w.result=observed;
    struct nrio_health_io io={NULL,watched_spare,mainPage,NULL,NULL,&w};
    struct nrio_health_report r;
    for (unsigned i=0;i<2;i++) {
        expected=i?NRIO_HEALTH_SPARE:0;
        visits=reports=0;
        assert(nrio_scan_nand_health(&io,0x100000,pages,&r));
        assert(visits==2*pages && reports==1 && r.spare==1 && w.checked==1 && w.repeated==i);
    }
}

static bool ecc_spare(void *ctx, uint32_t page, uint8_t *data)
{
    (void)ctx;
    memset(data,255,64);
    if (page%pages || page/pages<100 || page/pages>102) return true;
    data[0]=0x55; data[1]=0xaa; data[11]=data[15]=1;
    uint8_t buf[512], ecc[3];
    memset(buf,255,sizeof(buf));
    if (page/pages==100) buf[511]^=128;
    udisk_payload_ecc(buf,ecc);
    if (page/pages==101) ecc[0]^=1;
    if (page/pages==102) ecc[0]^=3;
    for (unsigned i=4;i<=12;i+=4) memcpy(data+i,ecc,3);
    return true;
}

int main(void)
{
    struct nrio_health_report result;
    for (pages=64; pages<=128; pages*=2) {
        watch_test();
        struct nrio_health_io classified={NULL,ecc_spare,mainPage,NULL,NULL,NULL};
        assert(nrio_scan_nand_health(&classified,0x100000,pages,&result));
        assert(result.ecc==3 && result.data_bit==1 && result.tag_bit==1 && result.uncorrectable==1);
        struct nrio_health_io io={NULL,spare,mainPage,record,NULL,NULL};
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
