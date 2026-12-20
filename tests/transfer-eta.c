#include "file-browser/transfer-eta.h"
#include <assert.h>
#include <string.h>

static void expect(const struct transfer_eta *e, uint64_t left, const char *expected)
{
    char text[31];
    eta_text(text, e, left);
    assert(!strcmp(text, expected));
}

int main(void)
{
    struct transfer_eta e = {0};
    assert(eta_sample(&e, ETA_COPY, 0, UINT32_MAX - 29));
    expect(&e, 1024, "Copy ETA --:--");
    assert(!eta_sample(&e, ETA_COPY, 32768, 29));
    assert(eta_sample(&e, ETA_COPY, 65536, 30));
    expect(&e, 65536 * 60 + 1, "Copy ETA 01:01 64 KiB/s");
    assert(eta_sample(&e, ETA_COPY, 65536 + 131072, 90));
    assert(e.rate == 81920);
    assert(eta_sample(&e, ETA_VERIFY, 0, 92));
    expect(&e, 0, "Verify ETA 00:00");
    assert(eta_sample(&e, ETA_VERIFY, 1024, 152));
    expect(&e, 3600 * 1024, "Verify ETA 1:00:00 1 KiB/s");
    expect(&e, UINT32_MAX, "Verify ETA 99h+ 1 KiB/s");
    assert(eta_sample(&e, ETA_VERIFY, 0, 153));
    expect(&e, 1024, "Verify ETA --:--");
    assert(eta_sample(&e, ETA_RESUME, 0, 200));
    assert(eta_sample(&e, ETA_RESUME, 32768, 320));
    expect(&e, 16384, "Resume ETA 00:01 16 KiB/s");
    assert(eta_sample(&e, ETA_COPY, 32768, 321));
    expect(&e, 16384, "Copy ETA --:--");
    assert(eta_sample(&e, ETA_COPY, 32768 + 1024, 441));
    expect(&e, 513, "Copy ETA 00:02 <1 KiB/s");
    e.phase = ETA_VERIFY;
    e.rate = 9999 * 1024;
    expect(&e, e.rate * 359999, "Verify ETA 99:59:59 9999 KiB/s");
    e.rate = 12 * 1024 * 1024;
    expect(&e, 1, "Verify ETA 00:01 12 MiB/s");
    puts("PASS transfer ETA, smoothing, timer wrap, resume, verification and display width");
}
