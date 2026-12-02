#include "update-file.h"
#include "updater.h"
#include <string.h>

enum { SECTORS_PER_ALLOCATION = UDISK_ALLOCATION_BYTES / UDISK_SECTOR_BYTES,
       PACKED_ALLOCATION = SECTORS_PER_ALLOCATION * UDISK_PACKED_SECTOR_BYTES,
       MAX_PACKED_BYTES = 0x200000 };

size_t udisk_update_file_size(size_t raw_bytes)
{
    if (!raw_bytes || raw_bytes > MAX_PACKED_BYTES / PACKED_ALLOCATION * UDISK_ALLOCATION_BYTES)
        return 0;
    return ((raw_bytes - 1) / UDISK_ALLOCATION_BYTES + 1) * PACKED_ALLOCATION;
}

bool udisk_build_update_file(FILE *input, FILE *output, size_t raw_bytes,
                             void (*progress)(size_t remaining))
{
    const size_t sectors = udisk_update_file_size(raw_bytes) / UDISK_PACKED_SECTOR_BYTES;
    if (!sectors) return false;
    uint8_t record[UDISK_PACKED_SECTOR_BYTES];
    for (size_t i = 0; i < sectors; ++i) {
        size_t take = raw_bytes < UDISK_SECTOR_BYTES ? raw_bytes : UDISK_SECTOR_BYTES;
        if (take && fread(record, 1, take, input) != take) return false;
        memset(record + take, 0xff, UDISK_SECTOR_BYTES - take);
        raw_bytes -= take;

        uint8_t *tag = record + UDISK_SECTOR_BYTES;
        udisk_payload_ecc(record, tag);
        if (i == sectors - 1) {
            // Stock 1.45 uses FF FF 00 on its last erased sector.
            // Do not replace the ECC of a non-erased final sector.
            size_t j = 0;
            while (j < UDISK_SECTOR_BYTES && record[j] == 0xff) ++j;
            if (j == UDISK_SECTOR_BYTES) tag[2] = 0;
            if (fgetc(input) != EOF || ferror(input)) return false;
        }

        if (fwrite(record, 1, sizeof(record), output) != sizeof(record)) return false;
        if (progress) progress(sectors - i - 1);
    }
    return true;
}
