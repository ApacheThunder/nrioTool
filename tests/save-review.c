#include "diagnostics/save-snapshot.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    assert(argc == 3 || argc == 4);
    struct save_review r;
    uint8_t *candidate = nrio_review_folder(argv[1], &r);
    printf("%s %s disk=%lu ram=%lu pending=%d export=%d eligible=%d\n", argv[1],
           nrio_review_label(r.state), (unsigned long)r.disk.seconds, (unsigned long)r.ram.seconds,
           r.pending, r.exported, r.eligible);
    fflush(stdout);
    assert((int)r.state == atoi(argv[2]));
    assert(!!candidate == r.eligible);
    if (argc == 4 && !strcmp(argv[3], "confirm")) {
        assert(candidate);
        char folder[48];
        assert(nrio_save_candidate(&r, candidate, folder));
    } else if (argc == 4) {
        assert(!candidate);
        assert(r.exported == !!atoi(argv[3]));
    }
    free(candidate);
}
