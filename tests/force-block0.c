#include "recovery_nand/raw_nand.h"
#include "recovery_nand/recovery.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static u8 flash[257 * PAGE_RECORD_SIZE], workspace[256 * PAGE_RECORD_SIZE];
static u8 old[sizeof(flash)];
static u32 pages, loaded;
static unsigned main_reads, spare_reads, erases, programs;
static bool reading_spare;
static int fail_main, fail_spare, bad_readback;
static u32 erased_pages[4];

bool nand_load_page(u32 page, bool spare)
{
    assert(page < 256);
    loaded = page;
    reading_spare = spare;
    if (spare) ++spare_reads;
    else ++main_reads;
    return erases || (int)page != (spare ? fail_spare : fail_main);
}

bool nand_read_sector(u32 column, u8 *buffer)
{
    assert(!reading_spare && column < SECTORS_PER_PAGE);
    memcpy(buffer, flash + loaded * PAGE_RECORD_SIZE + column * SECTOR_SIZE, SECTOR_SIZE);
    if (erases && (int)loaded == bad_readback && column == 0) buffer[0] ^= 1;
    return true;
}

bool nand_read_spare(u8 *buffer)
{
    assert(reading_spare);
    memcpy(buffer, flash + loaded * PAGE_RECORD_SIZE + PAGE_SIZE, SPARE_SIZE);
    return true;
}

bool nand_erase_block(u32 page)
{
    assert(page % pages == 0 && page + pages <= 256 && erases < 4);
    erased_pages[erases++] = page;
    memset(flash + page * PAGE_RECORD_SIZE, 0xff, pages * PAGE_RECORD_SIZE);
    return true;
}

bool nand_program_page(u32 page, const u8 *record)
{
    assert(erases && page >= erased_pages[erases - 1] && page < erased_pages[erases - 1] + pages);
    ++programs;
    memcpy(flash + page * PAGE_RECORD_SIZE, record, PAGE_RECORD_SIZE);
    return true;
}

static void reset(void)
{
    memcpy(flash, old, sizeof(flash));
    main_reads = spare_reads = erases = programs = 0;
    fail_main = fail_spare = bad_readback = -1;
    memset(workspace, 0x71, sizeof(workspace));
}

static void check_restore(u32 main_pages, bool spare)
{
    reset();
    // Supplied planes must not be read before erasing.
    if (main_pages) fail_main = 0;
    if (spare) fail_spare = 0;
    struct nrio_raw_write_error error = {0};
    u32 span = nrio_force_restore_pages(pages, main_pages);
    assert(span == (main_pages > pages ? main_pages : pages));
    assert(force_restore_block0(pages, workspace, main_pages, spare, &error));
    assert(erases == span / pages && programs == span);
    assert(main_reads == 2 * span - main_pages);
    assert(spare_reads == 2 * span - (spare ? pages : 0));
    for (u32 i = 0; i < erases; ++i)
        assert(erased_pages[i] == span - (i + 1) * pages);
    for (u32 page = 0; page < 257; ++page) {
        const u32 pos = page * PAGE_RECORD_SIZE;
        for (u32 i = 0; i < PAGE_RECORD_SIZE; ++i) {
            bool replaced = i < PAGE_SIZE ? page < main_pages : spare && page < pages;
            assert(flash[pos + i] == (replaced ? 0x71 : old[pos + i]));
        }
    }
}

int main(void)
{
    for (size_t i = 0; i < sizeof(old); ++i) old[i] = 0x30 + (i % 61);
    for (pages = 64; pages <= 128; pages *= 2) {
        check_restore(0, true);
        for (u32 count = 64; count <= 256; count *= 2) {
            check_restore(count, false);
            check_restore(count, true);
        }

        struct nrio_raw_write_error error = {0};
        reset();
        fail_spare = 255;
        assert(!force_restore_block0(pages, workspace, 256, true, &error));
        assert(error.stage == NRIO_RAW_WRITE_READ_BLOCK && error.page == 255);
        assert(!erases && !programs && !memcmp(flash, old, sizeof(flash)));
        assert(!force_restore_block0(pages, workspace, 0, false, &error) && !erases);
        assert(!force_restore_block0(pages, workspace, 192, true, &error) && !erases);
        assert(!force_restore_block0(1, workspace, 64, true, &error) && !erases);

        reset();
        bad_readback = 255;
        assert(!force_restore_block0(pages, workspace, 256, true, &error));
        assert(erases == 1 && error.stage == NRIO_RAW_WRITE_VERIFY_DATA && error.page == 255);
        assert(!memcmp(flash, old, (256 - pages) * PAGE_RECORD_SIZE));
    }
    puts("Force restore size, preservation, ordering and failure tests passed.");
}
