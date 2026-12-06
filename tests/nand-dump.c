/* cc -std=c11 -Wall -Wextra -Werror -Iarm9/source tests/nand-dump.c arm9/source/dump-cart/nand-dump.c -o /tmp/nand-dump && /tmp/nand-dump */
#include "dump-cart/nand-dump.h"

#include <assert.h>
#include <stddef.h>

enum { CHUNK = 32 };
struct mock {
    uint32_t first, total, done, staged, at, chunk;
    enum nrio_dump_result fail;
};

static bool keep_going(uint32_t done, void *context)
{
    struct mock *m = context;
    assert(done == m->done);
    return m->fail != NRIO_DUMP_CANCELLED || done < m->at;
}

static bool read_chunk(uint32_t lba, uint32_t count, void *buffer, void *context)
{
    struct mock *m = context;
    assert(lba == m->first + m->done && m->done < m->total);
    uint32_t remaining = m->total - m->done;
    assert(count == (remaining < m->chunk ? remaining : m->chunk));
    if (m->fail == NRIO_DUMP_READ_FAILED && m->done >= m->at) return false;
    m->staged = count;
    *(uint32_t *)buffer = lba;
    return true;
}

static bool save_chunk(const void *buffer, uint32_t count, void *context)
{
    struct mock *m = context;
    assert(*(const uint32_t *)buffer == m->first + m->done && count == m->staged);
    if (m->fail == NRIO_DUMP_SAVE_FAILED && m->done >= m->at) return false;
    m->done += count;
    m->staged = 0;
    return true;
}

static void run(uint32_t first, uint32_t sectors, uint32_t chunk, uint32_t at,
                enum nrio_dump_result expected, uint32_t copied)
{
    struct mock m = { .first = first, .total = sectors, .at = at, .chunk = chunk, .fail = expected };
    const struct nrio_dump_ops ops = { keep_going, read_chunk, save_chunk, &m };
    uint32_t buffer[CHUNK * NRIO_DUMP_SECTOR_BYTES / sizeof(uint32_t)], done;
    assert(nrio_stream_nand_dump(first, sectors, chunk, buffer, &ops, &done) == expected);
    assert(done == copied && m.done == copied);
}

int main(void)
{
    run(0x1000, 0x800, CHUNK, 0, NRIO_DUMP_OK, 0x800);
    run(UINT32_MAX, 2, CHUNK, 0, NRIO_DUMP_READ_FAILED, 0);
    run(0, NRIO_TEST_DUMP_SECTORS, 1, 0, NRIO_DUMP_OK, 3300);
    run(0, 35, CHUNK, 0, NRIO_DUMP_OK, 35); /* Exact short tail. */
    run(0, 262144, CHUNK, 0, NRIO_DUMP_OK, 262144); /* 128 MiB geometry. */
    run(0, 4194304, CHUNK, 0, NRIO_DUMP_OK, 4194304); /* 2 GiB geometry. */
    run(0, 262144, CHUNK, 0, NRIO_DUMP_CANCELLED, 0);
    run(0, 262144, CHUNK, CHUNK, NRIO_DUMP_CANCELLED, CHUNK);
    run(0, 262144, CHUNK, CHUNK, NRIO_DUMP_READ_FAILED, CHUNK);
    run(0, 262144, CHUNK, CHUNK, NRIO_DUMP_SAVE_FAILED, CHUNK);
}
