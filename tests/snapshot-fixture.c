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

int main(int argc, char **argv)
{
    assert(argc == 2);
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
