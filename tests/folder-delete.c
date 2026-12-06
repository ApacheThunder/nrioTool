#include "file-browser/folder-delete.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

static void touch_file(const char *path)
{
    FILE *file = fopen(path, "wb");
    assert(file && fclose(file) == 0);
}

static bool stop_after_one_removal(void)
{
    return access("partial/first", F_OK) == 0 && access("partial/second", F_OK) == 0;
}

int main(int argc, char **argv)
{
    assert(argc == 2 && chdir(argv[1]) == 0);
    struct nrio_delete_result result;
    assert(mkdir("empty", 0777) == 0);
    touch_file("empty/last");
    assert(!nrio_delete_folder("empty", false, NULL, &result) && result.error == ENOTEMPTY);
    assert(access("empty/last", F_OK) == 0);
    assert(unlink("empty/last") == 0);
    assert(nrio_delete_folder("empty", false, NULL, &result) && result.folders == 1);

    assert(mkdir("dir", 0777) == 0 && mkdir("dir/nested", 0777) == 0);
    touch_file("dir/nested/.hidden");
    touch_file("keep");
    assert(symlink("../keep", "dir/link") == 0);
    assert(nrio_delete_folder("dir", true, NULL, &result));
    assert(result.files == 2 && result.folders == 2);
    assert(access("dir", F_OK) != 0 && access("keep", F_OK) == 0);

    assert(mkdir("partial", 0777) == 0);
    touch_file("partial/first");
    touch_file("partial/second");
    assert(!nrio_delete_folder("partial", true, stop_after_one_removal, &result));
    assert(result.error == ECANCELED && result.files == 1 && result.folders == 0);
    assert(nrio_delete_folder("partial", true, NULL, &result));
    assert(result.files == 1 && result.folders == 1);
    assert(!nrio_delete_folder("/", true, NULL, &result) && result.error == EINVAL);
    assert(!nrio_delete_folder("cart:/", true, NULL, &result) && result.error == EINVAL);
    assert(!nrio_delete_folder("anything/..", true, NULL, &result) && result.error == EINVAL);
    puts("Same-session empty deletion, recursive opt-in, cancellation and root checks passed.");
}
