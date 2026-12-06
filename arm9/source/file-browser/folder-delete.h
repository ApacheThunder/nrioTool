#ifndef NRIO_FOLDER_DELETE_H
#define NRIO_FOLDER_DELETE_H

#include <stdbool.h>

enum { NRIO_DELETE_PATH_BYTES = 1024 };

struct nrio_delete_result {
    unsigned files, folders;
    int error;
    char failed_path[NRIO_DELETE_PATH_BYTES];
};

/* The non-recursive call removes only an empty folder. ENOTEMPTY lets
   the UI ask again before opting in to deletion of the contents. */
bool nrio_delete_folder(const char *path, bool recursive, bool (*poll)(void),
                        struct nrio_delete_result *result);

#endif
