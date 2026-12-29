// Recreate NAND spare bytes for known-good data. DiaSnap recorded the
// stripped data and bank states, not the original spare bytes.
#include "diagnostics/save-snapshot.h"
#include "../XuluMenu/arm9/source/native/banked.c"
#include <assert.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static uint8_t memory[3][2][BANK_BYTES] __attribute__((aligned(4)));
static unsigned reads[3], erased_mask;

static bool page(uint32_t address, uint8_t *data, uint8_t *spare)
{
    unsigned bank = (address - BANK_FIRST) / BANK_BYTES, off = address % BANK_BYTES;
    assert(bank < 2 && off % BANK_PAGE == 0);
    unsigned pass = reads[bank]++ / (BANK_BYTES / BANK_PAGE);
    assert(pass < 2);
    memcpy(data, memory[bank][pass] + off, BANK_PAGE);
    if (erased_mask & (1u << bank))
        memset(spare, 255, 64);
    else
        metadata(spare, data);
    return true;
}
bool nrio_read_save_window(uint8_t *data)
{
    assert(reads[2] < 2);
    memcpy(data, memory[2][reads[2]++], BANK_BYTES);
    return true;
}

static unsigned raw_reads;
static bool fail_raw, mismatch, retention_test;
bool nrio_read_raw_window(uint8_t *data)
{
    if (retention_test) {
        assert(reads[2]<2);
        memcpy(data,memory[2][reads[2]++],BANK_BYTES);
        return true;
    }
    assert(raw_reads < 2);
    memset(data, 0xff, BANK_BYTES);
    if (raw_reads++ && mismatch) data[BANK_BYTES-1] = 0;
    return !fail_raw || raw_reads == 1;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "raw")) {
        struct snapshot_result r;
        assert(nrio_snapshot_sram(&r) && r.stable_sram && r.files == 2 && !r.exported);
        raw_reads = 0;
        mismatch = true;
        assert(nrio_snapshot_sram(&r) && !r.stable_sram && r.files == 2 && r.warnings);
        raw_reads = 0;
        fail_raw = true;
        assert(!nrio_snapshot_sram(&r) && !r.stable_sram && r.files == 1);
        assert(!reads[0] && !reads[1] && !reads[2]);
        return 0;
    }
    if (!strcmp(argv[1], "retention")) {
        retention_test=true;
        struct retention_report report;
        char folder[48];
        assert(nrio_retention(true, folder, &report) == RETAIN_UNIFORM);
        memory[2][0][BANK_BYTES-1] = 1;
        reads[2] = 0;
        assert(nrio_retention(true, folder, &report) == RETAIN_UNSTABLE);
        memory[2][1][BANK_BYTES-1] = 1;
        reads[2] = 0;
        assert(nrio_retention(false, folder, &report) == RETAIN_ERROR);
        reads[2] = 0;
        assert(nrio_retention(true, folder, &report) == RETAIN_CAPTURED);
        assert(!strcmp(folder, "sd:/BATT000"));
        reads[2] = 0;
        assert(nrio_retention(false, folder, &report) == RETAIN_SAME);
        assert(!report.changed_bytes && !report.changed_bits);
        memory[2][1][0] = memory[2][0][0] = 42;
        reads[2] = 0;
        assert(nrio_retention(false, folder, &report) == RETAIN_CHANGED);
        assert(report.changed_bytes==1 && report.first_byte==0 && report.changed_bits==3);
        memset(memory[2],0,sizeof memory[2]);
        reads[2]=0;
        assert(nrio_retention(false,folder,&report)==RETAIN_CHANGED && report.uniform_now);
        assert(report.first_byte==BANK_BYTES-1 && report.changed_bytes==1 && report.changed_bits==1);
        memory[2][1][0]=memory[2][0][0]=42;
        reads[2] = 0;
        assert(nrio_retention(true, folder, &report) == RETAIN_CAPTURED);
        assert(!strcmp(folder, "sd:/BATT001"));
        assert(!truncate("sd:/BATT001/RAM1.BIN", BANK_BYTES - 1));
        reads[2] = 0;
        assert(nrio_retention(false, folder, &report) == RETAIN_ERROR);
        puts("PASS SRAM retention");
        return 0;
    }
    erased_mask = atoi(argv[1]);
    for (unsigned i = 0; i < 3; i++)
        for (unsigned j = 0; j < 2; j++) {
            char file[32];
            snprintf(file, sizeof file, "%s%u.BIN", ((const char *[]){"LOW", "HIGH", "SRAM"})[i],
                     j);
            FILE *f = fopen(file, "rb");
            assert(f && fread(memory[i][j], 1, BANK_BYTES, f) == BANK_BYTES && !fclose(f));
        }
    struct bank_device d = {128, 0x1000000, 0xf00000, page, NULL, NULL};
    struct snapshot_result r;
    bool ok = nrio_snapshot(&r, &d, "/BANKTEST/BADAE.SAV");
    printf("%s %d %u %d\n", r.folder, ok, r.warnings, r.exported);
    return 0;
}
