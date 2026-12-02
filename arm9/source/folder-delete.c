#include "folder-delete.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { MAX_DEPTH = 32 };

struct child {
    struct child *next;
    char name[];
};

static int remove_directory(const char *path)
{
#ifdef ARM9
    // Legacy libfat provides unlink for empty directories, but no rmdir hook.
    return unlink(path);
#else
    return rmdir(path);
#endif
}

static bool valid_part(const char *s, size_t len)
{
    return len && !(len == 1 && s[0] == '.') &&
           !(len == 2 && s[0] == '.' && s[1] == '.') &&
           !memchr(s, ':', len) && !memchr(s, '\\', len);
}

static bool valid_path(const char *path)
{
    if (!path || strlen(path) >= NRIO_DELETE_PATH_BYTES) return false;
    const char *part = strchr(path, ':');
    part = part ? part + 1 : path;
    if (*part == '/') ++part;
    for (;;) {
        const char *slash = strchr(part, '/');
        if (!slash) return valid_part(part, strlen(part));
        if (!valid_part(part, slash - part)) return false;
        part = slash + 1;
    }
}

static bool remove_tree(struct nrio_delete_result *r, bool (*poll)(void), unsigned depth)
{
    if (poll && !poll()) { r->error = ECANCELED; return false; }
    if (depth == MAX_DEPTH) { r->error = ELOOP; return false; }

    char *path = r->failed_path;
    DIR *dir = opendir(path);
    if (!dir) { r->error = errno; return false; }

    // Finish enumerating and close the FAT iterator before altering the directory.
    struct child *list = NULL, **tail = &list;
    const size_t used = strlen(path);
    for (;;) {
        if (poll && !poll()) { r->error = ECANCELED; break; }
        errno = 0;
        const struct dirent *ent = readdir(dir);
        if (!ent) { r->error = errno; break; }
        const char *name = ent->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        const size_t len = strlen(name);
        if (used + 1 + len >= sizeof(r->failed_path)) { r->error = ENAMETOOLONG; break; }
        if (!valid_part(name, len) || strchr(name, '/')) { r->error = EINVAL; break; }

        struct child *entry = malloc(sizeof(*entry) + len + 1);
        if (!entry) { r->error = ENOMEM; break; }
        entry->next = NULL;
        memcpy(entry->name, name, len + 1);
        *tail = entry;
        tail = &entry->next;
    }
    if (closedir(dir) && !r->error) r->error = errno;

    while (list) {
        struct child *entry = list;
        list = entry->next;
        if (!r->error && poll && !poll()) r->error = ECANCELED;
        if (!r->error) {
            path[used] = '/';
            strcpy(path + used + 1, entry->name);
            struct stat st;
#ifdef ARM9
            // FAT has no symbolic links.
            int status = stat(path, &st);
#else
            int status = lstat(path, &st);
#endif
            if (status) r->error = errno;
            else if (S_ISDIR(st.st_mode)) remove_tree(r, poll, depth + 1);
            else if (unlink(path)) r->error = errno;
            else ++r->files;
            if (!r->error) path[used] = 0;
        }
        free(entry);
    }
    if (r->error) return false;
    if (poll && !poll()) { r->error = ECANCELED; return false; }
    if (remove_directory(path)) { r->error = errno; return false; }
    ++r->folders;
    return true;
}

bool nrio_delete_folder(const char *path, bool recursive, bool (*poll)(void),
                        struct nrio_delete_result *r)
{
    *r = (struct nrio_delete_result){0};
    if (!valid_path(path)) { r->error = EINVAL; return false; }
    strcpy(r->failed_path, path);
    if (poll && !poll()) { r->error = ECANCELED; return false; }

    struct stat st;
#ifdef ARM9
    int status = stat(path, &st);
#else
    int status = lstat(path, &st);
#endif
    if (status) { r->error = errno; return false; }
    if (!S_ISDIR(st.st_mode)) { r->error = ENOTDIR; return false; }
    if (recursive) return remove_tree(r, poll, 0);
    if (remove_directory(path)) { r->error = errno; return false; }
    r->folders = 1;
    return true;
}
