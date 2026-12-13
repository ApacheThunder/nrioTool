#include "file-browser/file-transfer.h"
#include "file-browser/save-export.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned reads;
static bool unstable, blank;

bool nrio_read_save_window(uint8_t *out)
{
    ++reads;
    memset(out, 0xff, NRIO_SAVE_WINDOW);
    if (!blank) out[0] = unstable ? reads : 0x56;
    return true;
}

static void put(const char *path, const void *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, size, f) == size && !fclose(f));
}

static void journal(const char *path)
{
    uint8_t record[1024] = {0};
    unsigned n = strlen(path) + 1;
    uint16_t crc = 0xffff;
    for (unsigned i = 0; i < n; ++i) {
        crc ^= (uint8_t)path[i];
        for (unsigned j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
    }
    for (unsigned i = 0; i < 3; ++i) {
        record[2*i] = n;
        record[6+2*i] = crc;
        record[7+2*i] = crc >> 8;
        memcpy(record + 12 + n*i, path, n);
    }
    put("cart:/dsystem/lastsave.sdb", record, 12 + 3*n);
}

int main(int argc, char **argv)
{
    assert(argc == 2 && !chdir(argv[1]));
    assert(!mkdir("sd:", 0700) && !mkdir("cart:", 0700) && !mkdir("cart:/dsystem", 0700));
    const char *src = "cart:/Tetris DS.SAV", *dst = "sd:/Tetris DS.SAV";
    put(dst, "old", 3);
    put(src, "\xff", 1);
    journal("/Other.SAV");
    assert(nrio_file_transfer(src, dst, false, true, NULL, NULL) == NRIO_FILE_BLANK_SAVE && !reads);
    journal("/Tetris DS.sav");
    assert(nrio_file_transfer(src, dst, true, true, NULL, NULL) == NRIO_FILE_PENDING_MOVE);
    unstable = true;
    assert(nrio_file_transfer(src, dst, false, true, NULL, NULL) == NRIO_FILE_PENDING_FAILED);
    unstable = false;
    blank = true;
    assert(nrio_file_transfer(src, dst, false, true, NULL, NULL) == NRIO_FILE_BLANK_SAVE);
    FILE *f = fopen(dst, "rb");
    assert(f && fgetc(f) == 'o' && !fclose(f));
    blank = false;
    assert(nrio_file_transfer(src, dst, false, true, NULL, NULL) == NRIO_FILE_OK);
    f = fopen(dst, "rb");
    assert(f && fgetc(f) == 0x56 && !fclose(f));
    struct stat st;
    assert(!stat(dst, &st) && st.st_size == NRIO_SAVE_WINDOW);
    assert(!stat(src, &st) && st.st_size == 1);
    assert(!unlink(src));
    assert(nrio_file_transfer(src, dst, false, true, NULL, NULL) == NRIO_FILE_OK);
    assert(!access("cart:/dsystem/lastsave.sdb", F_OK));
    puts("Pending save export, erased and unstable reads, and destination protection passed.");
}
