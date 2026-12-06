#include "file-browser/folder-copy.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *content)
{
    FILE *f = fopen(path, "wb");
    assert(f);
    assert(fwrite(content, 1, strlen(content), f) == strlen(content));
    assert(fclose(f) == 0);
}

static void expect(const char *path, const char *value)
{
    char buf[64];
    FILE *f = fopen(path, "rb");
    assert(f);
    assert(fread(buf, 1, sizeof(buf), f) == strlen(value));
    assert(!memcmp(buf, value, strlen(value)));
    assert(fclose(f) == 0);
}

static bool cancel_verify(void *context, bool verify, uint64_t done, uint64_t total)
{
    (void)context;
    (void)done;
    (void)total;
    return !verify;
}

int main(int argc, char **argv)
{
    assert(argc == 2 && chdir(argv[1]) == 0);
    assert(!mkdir("sd", 0777) && !mkdir("cart", 0777));
    assert(!mkdir("sd/Homebrew", 0777) && !mkdir("sd/Homebrew/Benchmarks", 0777));
    assert(!mkdir("sd/Homebrew/Empty", 0777));
    put("sd/Homebrew/Menu.nds", "menu");
    put("sd/Homebrew/Benchmarks/New.nds", "new");
    struct nrio_folder_stats s;
    assert(nrio_folder_copy("sd/Homebrew", NULL, &s, NULL, NULL, NULL, NULL) == NRIO_FOLDER_OK);
    assert(s.files == 2 && s.bytes == 7 && !s.copied);
    assert(nrio_folder_copy("sd/Homebrew", "SD/homebrew/Self", &s, NULL, NULL, NULL, NULL)
           == NRIO_FOLDER_OVERLAP);
    assert(nrio_folder_copy("sd/Homebrew/Benchmarks", "sd/Homebrew", &s, NULL, NULL, NULL, NULL)
           == NRIO_FOLDER_OVERLAP);
    assert(access("sd/Homebrew/Self", F_OK));
    assert(nrio_folder_copy("sd/Homebrew", "cart/Homebrew", &s, NULL, NULL, NULL, NULL) == NRIO_FOLDER_OK);
    assert(s.copied == 2 && !s.skipped);
    expect("cart/Homebrew/Menu.nds", "menu");
    expect("cart/Homebrew/Benchmarks/New.nds", "new");
    struct stat st;
    assert(!stat("cart/Homebrew/Empty", &st) && S_ISDIR(st.st_mode));
    put("cart/Homebrew/Menu.nds", "already here");
    put("sd/Homebrew/Benchmarks/Previous.nds", "previous");
    assert(nrio_folder_copy("sd/Homebrew", "cart/Homebrew", &s, NULL, NULL, NULL, NULL) == NRIO_FOLDER_OK);
    assert(s.copied == 1 && s.skipped == 2);
    expect("cart/Homebrew/Menu.nds", "already here");
    expect("cart/Homebrew/Benchmarks/Previous.nds", "previous");
    expect("sd/Homebrew/Menu.nds", "menu");

    put("cart/File", "do not touch");
    assert(nrio_folder_copy("sd/Homebrew", "cart/File", &s, NULL, NULL, NULL, NULL)
           == NRIO_FOLDER_FAILED);
    expect("cart/File", "do not touch");
    assert(!mkdir("sd/Single", 0777));
    put("sd/Single/Test.nds", "test");
    assert(nrio_folder_copy("sd/Single", "cart/Cancelled", &s, NULL, NULL, cancel_verify, NULL)
           == NRIO_FOLDER_CANCELLED);
    assert(!s.copied && access("cart/Cancelled/Test.nds", F_OK) &&
           access("cart/Cancelled/NRIO0000.TMP", F_OK));
    expect("sd/Single/Test.nds", "test");

    // The two endpoints are different paths to the same directory.
    assert(!symlink("Homebrew", "sd/Alias"));
    assert(nrio_folder_copy("sd/Homebrew", "sd/Alias", &s, NULL, NULL, NULL, NULL)
           == NRIO_FOLDER_OVERLAP);
    puts("Folder scan, nested copy, merge, collisions, cancellation and alias checks passed.");
}
