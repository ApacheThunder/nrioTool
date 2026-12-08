/* A supported cart after firmware install, with no FAT, bitmap, or FTL map. */
#include "udisk/format-native.h"
#include "udisk/runtime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { PAGE = UDISK_NATIVE_PAGE, RECORD = UDISK_NATIVE_RECORD, MAX_RECORDS = 1024 };
static uint8_t image[MAX_RECORDS][RECORD];
static uint32_t address[MAX_RECORDS], used;
static uint32_t map_begin, data_begin, bitmap_begin, erase_pages;
static bool full;
static unsigned erases;

static unsigned find(uint32_t page)
{
    unsigned i = 0;
    while (i < used && address[i] != page) ++i;
    return i;
}

static bool read_record(void *context, uint32_t page, uint8_t *record)
{
    (void)context;
    unsigned i = find(page);
    if (i < used) memcpy(record, image[i], RECORD);
    else memset(record, 0xff, RECORD);
    return true;
}

static bool erase_block(void *context, uint32_t page)
{
    (void)context;
    assert(!(page % erase_pages));
    assert(page >= (full ? bitmap_begin : map_begin) / PAGE);
    ++erases;
    for (unsigned i = 0; i < used;) {
        if (address[i] >= page && address[i] - page < erase_pages) {
            --used;
            if (i != used) {
                address[i] = address[used];
                memcpy(image[i], image[used], RECORD);
            }
        } else {
            ++i;
        }
    }
    return true;
}

static bool program_record(void *context, uint32_t page, const uint8_t *record)
{
    (void)context;
    assert(page >= (full ? bitmap_begin : map_begin) / PAGE);
    assert(used < MAX_RECORDS && find(page) == used);
    address[used] = page;
    memcpy(image[used++], record, RECORD);
    return true;
}

int main(void)
{
    for (erase_pages = 64; erase_pages <= 128; erase_pages *= 2) {
        data_begin = erase_pages == 64 ? 0x800000 : 0x1000000;
        const uint32_t sectors = erase_pages == 64 ? 0x40000 : 0x200000;
        struct udisk_ftl_metadata meta;
        assert(udisk_ftl_metadata_ranges(data_begin, erase_pages * PAGE, &meta));
        bitmap_begin = meta.bad_block_begin;
        map_begin = meta.physical_table_begin;
        for (unsigned mode = 0; mode < 3; ++mode) {
            full = mode == 2;
            used = erases = 0;
            const struct udisk_native_format_io io = {NULL, read_record, erase_block, program_record, NULL};
            struct udisk_native_format_report report;
            uint32_t data_lba = 0;
            bool ok = mode == 0 ? udisk_native_quick_format(&io, sectors, erase_pages, &report) :
                      mode == 1 ? udisk_native_aligned_32k_format(&io, sectors, erase_pages, &report, &data_lba) :
                                  udisk_native_full_format(&io, sectors, erase_pages, &report);
            assert(ok && report.stage == UDISK_FORMAT_COMPLETE && report.sectors && erases);
            assert(report.bad_blocks == 0 && report.map_address == map_begin);
            unsigned map = find(map_begin / PAGE);
            assert(map < used && image[map][PAGE + 7] == 0xab);
            if (full) {
                unsigned bitmap = find(bitmap_begin / PAGE);
                assert(report.bitmap_address == bitmap_begin && bitmap < used && image[bitmap][PAGE + 7] == 0xaa);
            }
            const uint32_t first = data_begin / PAGE + 62 * erase_pages / 4;
            unsigned boot = find(first);
            assert(boot < used && image[boot][510] == 0x55 && image[boot][511] == 0xaa);
            assert(image[boot][13] == (mode == 1 ? 64 : 128));
        }
    }
    puts("Blank NAND filesystem creation passed for Quick, Full and 32 KiB format on both geometries.");
}
