#include "folder-copy.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

enum { PATH_BYTES = 1024, MAX_DEPTH = 32 };

struct walk {
    char source[PATH_BYTES], dest[PATH_BYTES];
    struct nrio_folder_stats *stats;
    struct stat src, dst;  // Reused between entries, not kept on the DS stack.
    nrio_folder_poll poll;
    nrio_folder_file file;
    nrio_file_progress progress;
    void *context;
    bool copy, same_volume;
};

static bool overlaps(const char *parent, const char *child)
{
    size_t n = strlen(parent);
    return !strncasecmp(parent, child, n) && (!child[n] || child[n] == '/');
}

static bool same_volume(const char *a, const char *b)
{
    const char *x = strchr(a, ':'), *y = strchr(b, ':');
    return (!x && !y) || (x && y && x - a == y - b && !strncasecmp(a, b, x - a));
}

static enum nrio_folder_result walk_dir(struct walk *w, unsigned depth)
{
    if (w->poll && !w->poll(w->context)) return NRIO_FOLDER_CANCELLED;
    if (depth == MAX_DEPTH) return NRIO_FOLDER_FAILED;
    if (stat(w->source, &w->src) || !S_ISDIR(w->src.st_mode)) return NRIO_FOLDER_FAILED;
    if (w->copy) {
        if (stat(w->dest, &w->dst) == 0) {
            if (!S_ISDIR(w->dst.st_mode)) return NRIO_FOLDER_FAILED;
            if (w->same_volume && w->src.st_ino && w->src.st_ino == w->dst.st_ino && w->src.st_dev == w->dst.st_dev)
                return NRIO_FOLDER_OVERLAP;
        } else if (errno != ENOENT || mkdir(w->dest, 0777)) return NRIO_FOLDER_FAILED;
    }
    DIR *dp = opendir(w->source);
    if (!dp) return NRIO_FOLDER_FAILED;
    const size_t src_len = strlen(w->source), dst_len = strlen(w->dest);
    enum nrio_folder_result result = NRIO_FOLDER_OK;
    while (result == NRIO_FOLDER_OK) {
        if (w->poll && !w->poll(w->context)) { result = NRIO_FOLDER_CANCELLED; break; }
        errno = 0;
        struct dirent *ent = readdir(dp);
        if (!ent) {
            if (errno) result = NRIO_FOLDER_FAILED;
            break;
        }
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        size_t len = strlen(ent->d_name);
        if (!nrio_file_valid_name(ent->d_name) || src_len + 1 + len >= PATH_BYTES ||
            (w->copy && dst_len + 1 + len >= PATH_BYTES) ||
            (ent->d_type != DT_REG && ent->d_type != DT_DIR && ent->d_type != DT_UNKNOWN)) {
            result = NRIO_FOLDER_FAILED;
            break;
        }
        w->source[src_len] = '/';
        memcpy(w->source + src_len + 1, ent->d_name, len + 1);
        if (w->copy) {
            w->dest[dst_len] = '/';
            memcpy(w->dest + dst_len + 1, ent->d_name, len + 1);
        }
        if (stat(w->source, &w->src)) result = NRIO_FOLDER_FAILED;
        else if (S_ISDIR(w->src.st_mode)) result = walk_dir(w, depth + 1);
        else if (!S_ISREG(w->src.st_mode) || w->src.st_size < 0 ||
                 (uint64_t)w->src.st_size > UINT64_MAX - w->stats->bytes) result = NRIO_FOLDER_FAILED;
        else {
            w->stats->bytes += w->src.st_size;
            ++w->stats->files;
            if (w->copy) {
                if (w->file) w->file(w->context, w->source + src_len + 1, w->stats->files);
                enum nrio_file_result file = nrio_file_transfer(w->source, w->dest, false,
                    false, w->progress, w->context);
                if (file == NRIO_FILE_OK) ++w->stats->copied;
                else if (file == NRIO_FILE_EXISTS) {
                    // Merge with existing files only, not a file/folder name collision.
                    if (!stat(w->dest, &w->dst) && S_ISREG(w->dst.st_mode)) ++w->stats->skipped;
                    else result = NRIO_FOLDER_FAILED;
                } else result = file == NRIO_FILE_CANCELLED ? NRIO_FOLDER_CANCELLED : NRIO_FOLDER_FAILED;
            }
        }
        w->source[src_len] = 0;
        w->dest[dst_len] = 0;
    }
    if (closedir(dp) && result == NRIO_FOLDER_OK) result = NRIO_FOLDER_FAILED;
    return result;
}

enum nrio_folder_result nrio_folder_copy(const char *source, const char *dest,
    struct nrio_folder_stats *stats, nrio_folder_poll poll, nrio_folder_file file,
    nrio_file_progress progress, void *context)
{
    *stats = (struct nrio_folder_stats){0};
    if (!*source || strlen(source) >= PATH_BYTES || (dest && (!*dest || strlen(dest) >= PATH_BYTES)))
        return NRIO_FOLDER_FAILED;
    if (dest && (overlaps(source, dest) || overlaps(dest, source))) return NRIO_FOLDER_OVERLAP;
    struct walk *w = calloc(1, sizeof(*w));
    if (!w) return NRIO_FOLDER_FAILED;
    strcpy(w->source, source);
    if (dest) strcpy(w->dest, dest);
    w->stats = stats;
    w->poll = poll;
    w->file = file;
    w->progress = progress;
    w->context = context;
    w->copy = dest != NULL;
    w->same_volume = dest && same_volume(source, dest);
    enum nrio_folder_result result = walk_dir(w, 0);
    free(w);
    return result;
}
