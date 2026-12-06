#ifndef NRIO_FOLDER_COPY_H
#define NRIO_FOLDER_COPY_H

#include "file-transfer.h"

enum nrio_folder_result {
    NRIO_FOLDER_OK, NRIO_FOLDER_CANCELLED, NRIO_FOLDER_OVERLAP, NRIO_FOLDER_FAILED
};

struct nrio_folder_stats {
    uint64_t bytes;
    unsigned files, copied, skipped;
};

typedef bool (*nrio_folder_poll)(void *context);
typedef void (*nrio_folder_file)(void *context, const char *name, unsigned index);

// A null destination scans only. Copying merges directories, never replaces files.
enum nrio_folder_result nrio_folder_copy(const char *source, const char *dest,
    struct nrio_folder_stats *stats, nrio_folder_poll poll, nrio_folder_file file,
    nrio_file_progress progress, void *context);

#endif
