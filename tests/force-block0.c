#include "recovery_nand/raw_nand.h"
#include "recovery_nand/recovery.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static u8 flash[NRIO_RAW_WORKSPACE_BYTES], image[sizeof(flash)], workspace[sizeof(flash)];
static u8 old[sizeof(flash)];
static u32 pages, loaded;
static unsigned main_reads, spare_reads, erases, programs;
static bool reading_spare, fail_main, fail_spare, bad_readback;

bool nand_load_page(u32 page, bool spare)
{
    assert(page < pages);
    loaded = page;
    reading_spare = spare;
    if (spare) ++spare_reads;
    else ++main_reads;
    return spare ? !fail_spare : !fail_main;
}

bool nand_read_sector(u32 column, u8 *buffer)
{
    assert(!reading_spare && column < SECTORS_PER_PAGE);
    memcpy(buffer, flash + loaded * PAGE_RECORD_SIZE + column * SECTOR_SIZE, SECTOR_SIZE);
    if (bad_readback && erases && loaded == 3 && column == 0) buffer[0] ^= 1;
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
    assert(page == 0);
    ++erases;
    memset(flash, 0xff, pages * PAGE_RECORD_SIZE);
    // Simulate a block that could not be read before being restored.
    fail_main = fail_spare = false;
    return true;
}

bool nand_program_page(u32 page, const u8 *record)
{
    assert(erases == 1 && page < pages);
    ++programs;
    memcpy(flash + page * PAGE_RECORD_SIZE, record, PAGE_RECORD_SIZE);
    return true;
}

static void reset(void)
{
    memcpy(flash, old, sizeof(flash));
    main_reads = spare_reads = erases = programs = 0;
    fail_main = fail_spare = bad_readback = false;
}

int main(void)
{
    memset(old, 0x35, sizeof(old));
    memset(image, 0x71, sizeof(image));
    for (pages = 64; pages <= 128; pages *= 2) {
        struct nrio_raw_write_error error = {0};
        reset();
        fail_main = fail_spare = true;
        assert(force_restore_block0(pages, workspace, image, NRIO_FORCE_MAIN | NRIO_FORCE_SPARE, &error));
        assert(erases == 1 && programs == pages && main_reads == pages && spare_reads == pages);
        assert(memcmp(flash, image, pages * PAGE_RECORD_SIZE) == 0);

        for (unsigned plane = NRIO_FORCE_MAIN; plane <= NRIO_FORCE_SPARE; ++plane) {
            reset();
            fail_main = plane == NRIO_FORCE_MAIN;
            fail_spare = plane == NRIO_FORCE_SPARE;
            assert(force_restore_block0(pages, workspace, image, plane, &error));
            assert(main_reads == (plane == NRIO_FORCE_MAIN ? pages : pages * 2));
            assert(spare_reads == (plane == NRIO_FORCE_SPARE ? pages : pages * 2));
            for (u32 page = 0; page < pages; ++page) {
                u32 i = page * PAGE_RECORD_SIZE;
                assert(!memcmp(flash + i, (plane == NRIO_FORCE_MAIN ? image : old) + i, PAGE_SIZE));
                assert(!memcmp(flash + i + PAGE_SIZE,
                               (plane == NRIO_FORCE_SPARE ? image : old) + i + PAGE_SIZE, SPARE_SIZE));
            }
        }

        reset();
        fail_spare = true;
        assert(!force_restore_block0(pages, workspace, image, NRIO_FORCE_MAIN, &error));
        assert(error.stage == NRIO_RAW_WRITE_READ_BLOCK && !erases && !programs);
        assert(!memcmp(flash, old, sizeof(flash)));
        assert(!force_restore_block0(pages, workspace, image, 0, &error) && !erases);
        assert(!force_restore_block0(1, workspace, image, NRIO_FORCE_MAIN, &error) && !erases);
        reset();
        bad_readback = true;
        assert(!force_restore_block0(pages, workspace, image, NRIO_FORCE_MAIN | NRIO_FORCE_SPARE, &error));
        assert(erases == 1 && error.stage == NRIO_RAW_WRITE_VERIFY_DATA && error.page == 3);
    }
    puts("64/128-page force restore, preservation, erase limits and readback checks passed.");
}
