#include "file-transfer.h"
#include "save-export.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { CHUNK = 32768, PATH_BYTES = 1024 };

#include "resume.inc"
unsigned nrio_indexed_chunks;
#ifdef ARM9
#include "copy-index.inc"
#endif

bool nrio_file_valid_name(const char *name)
{
    size_t n = strlen(name);
    if (!n || n > 255 || name[0] == ' ' || name[n-1] == ' ' || name[n-1] == '.')
        return false;
    for (size_t i = 0; i < n; ++i)
        if ((unsigned char)name[i] < 32 || strchr("\\/:*?\"<>|", name[i])) return false;
    return true;
}

/* Reserve a new name in the destination directory, never truncate a user file.
   8.3 names also work with the retained version of libfat. */
static int reserve(const char *dest, const char *ext, char path[PATH_BYTES])
{
    const char *slash = strrchr(dest, '/');
    int prefix = slash ? (int)(slash - dest + 1) : 0;
    for (unsigned i = 0; i < 256; ++i) {
        int n = snprintf(path, PATH_BYTES, "%.*sNRIO%04X.%s", prefix, dest, i, ext);
        if (n < 0 || n >= PATH_BYTES) return -1;
        if (!strcasecmp(path, dest)) continue;
        int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0666);
        if (fd >= 0 || errno != EEXIST) return fd;
    }
    return -1;
}

enum nrio_file_result nrio_file_transfer(const char *source, const char *dest,
                                        bool move, bool replace,
                                        nrio_file_progress progress, void *context)
{
    nrio_transfer = (struct nrio_transfer_info){.phase="Check files"};
    struct stat src = {0}, old;
    const char *ext = strrchr(source, '.');
    bool exporting = !strncasecmp(source, "cart:/", 6) && !strncasecmp(dest, "sd:/", 4) &&
                     ext && !strcasecmp(ext, ".sav");
    char owner[NRIO_SAVE_NAME];
    bool pending = exporting && nrio_pending_save(owner) && !strcasecmp(source + 5, owner);
    if (pending && move) return NRIO_FILE_PENDING_MOVE;
    if (!strcasecmp(source, dest)) return NRIO_FILE_FAILED;
    if (stat(source, &src)) {
        // A first save can still exist only in battery-backed SRAM.
        if (!pending || errno != ENOENT) return NRIO_FILE_FAILED;
    } else if (!S_ISREG(src.st_mode) || src.st_size < 0) return NRIO_FILE_FAILED;
    if (pending && src.st_size > NRIO_SAVE_WINDOW) return NRIO_FILE_PENDING_FAILED;
    bool exists = stat(dest, &old) == 0;
    if (!exists && errno != ENOENT) return NRIO_FILE_FAILED;
    if (exists && !replace) return NRIO_FILE_EXISTS;
    if (exists && !S_ISREG(old.st_mode)) return NRIO_FILE_FAILED;

    /* A non-replacing move on one mounted volume just renames the file. */
    const char *sdev = strchr(source, ':'), *ddev = strchr(dest, ':');
    bool same_volume = sdev && ddev && sdev - source == ddev - dest &&
        !strncasecmp(source, dest, sdev - source);
    if (exists && (same_volume || (!sdev && !ddev)) &&
        src.st_ino && src.st_ino == old.st_ino && src.st_dev == old.st_dev)
        return NRIO_FILE_FAILED;
    if (move && !exists && same_volume)
        return rename(source, dest) == 0 ? NRIO_FILE_OK : NRIO_FILE_FAILED;

    enum nrio_file_result result = NRIO_FILE_FAILED;
    // Keep the temporary names with the I/O buffers, not on ARM9's DTCM stack.
    uint8_t *buf = malloc(2 * CHUNK + 3 * PATH_BYTES);
    if (!buf) return result;
    char *temp = (char *)buf + 2 * CHUNK;
    char *backup = temp + PATH_BYTES;
    char *record = backup + PATH_BYTES;
    int in = -1, out = -1;
    uint8_t *snapshot = NULL;
    bool blank = exporting;
    bool temporary = false;
#ifdef ARM9
    struct copy_index index={0};
#endif
    uint64_t total = (uint64_t)src.st_size;
    if (pending) {
        result = NRIO_FILE_PENDING_FAILED;
        snapshot = malloc(2 * NRIO_SAVE_WINDOW);
        if (!snapshot || !nrio_read_save_window(snapshot) ||
            !nrio_read_save_window(snapshot + NRIO_SAVE_WINDOW) ||
            memcmp(snapshot, snapshot + NRIO_SAVE_WINDOW, NRIO_SAVE_WINDOW) ||
            !nrio_pending_save(owner) || strcasecmp(source + 5, owner)) goto done;
        total = NRIO_SAVE_WINDOW;
        result = NRIO_FILE_FAILED;
    } else {
        nrio_transfer.phase = "Open source";
        in = open(source,O_RDONLY);
        if (in < 0) goto done;
    }

    nrio_transfer.phase = "Create temporary file";
    uint64_t existing = 0;
    bool resume = total >= CHECKPOINT && total <= INT32_MAX &&
                  !strncasecmp(source,"sd:/",4) && !strncasecmp(dest,"cart:/",6);
    if (resume) {
        out = resume_open(source,dest,total,temp,record,buf,&existing);
        if (out < 0) goto done;
        nrio_transfer.resume_bytes = existing;
        nrio_transfer.retained = true;
    } else {
        out = reserve(dest, "TMP", temp);
        if (out < 0) goto done;
    }
    temporary = true;

    // Recheck every retained chunk against the current source. Torn tails
    // are overwritten starting at the last complete chunk boundary.
    // A repair during verification requires one more closed-file check.
    // The last pass never rewrites the file, even on unstable media.
    unsigned passes = 2;
    for (unsigned verify=0; verify<passes; ++verify) {
        if (verify) {
            if (!sync_copy(out)) goto done;
            int closed = close(out);
            out = -1;
            if (closed) goto done;
            nrio_transfer.phase = "Reopen for verify";
            out = open(temp,verify == 2 ? O_RDONLY : O_RDWR);
            if (out < 0 || (in >= 0 && !seek_copy(in,0))) goto done;
#ifdef ARM9
            if (resume && ext && (!strcasecmp(ext,".nds") || !strcasecmp(ext,".dsi") || !strcasecmp(ext,".srl"))) index_begin(&index,temp,total);
#endif
        }
        uint64_t pos = 0;
        for (;;) {
            nrio_transfer.offset = pos;
            nrio_transfer.phase = verify ? "Verify" : pos < existing ? "Resume" : "Write";
            if (progress && !progress(context,verify,pos,total)) {
                result = NRIO_FILE_CANCELLED;
                goto done;
            }
            if (pos == total) break;
            size_t n = total-pos < CHUNK ? (size_t)(total-pos) : CHUNK;
            nrio_transfer.phase = "Read source";
            if (snapshot) memcpy(buf,snapshot+pos,n);
            else if (!chunk_io(in,buf,n,pos,false)) goto done;
            if (blank) {
                for (size_t i=0; i<n; ++i)
                    if (buf[i]!=0xff) { blank=false; break; }
            }
            if (verify || pos+n <= existing) {
                nrio_transfer.phase = "Read destination";
#ifdef ARM9
                if (verify && index.cache) {
                    if (!pos) index.cache->key.header=b7_hash(buf,512);
                    index_watch(&index,pos/16384,n/16384);
                }
#endif
                if (!chunk_io(out,buf+CHUNK,n,pos,false)) goto done;
#ifdef ARM9
                // Retry reads are unobserved. Never trust a mismatched first read.
                bool verified_chunk=!memcmp(buf,buf+CHUNK,n);
                for (unsigned j=0;j<nrio_observer.count;j++)
                    index.cache->tag[pos/16384+j]=verified_chunk ? copy_tag(&nrio_observer.block[j]) : 1;
                nrio_observer.count=0;
#endif
                if (!memcmp(buf,buf+CHUNK,n)) {
                    if (!verify) nrio_transfer.resumed += n;
                } else {
                    // Require a stable source before rewriting a mismatch.
                    // Retry the destination read first in case it was transient.
                    bool matched = false;
                    for (unsigned attempt=0; attempt<ATTEMPTS; ++attempt) {
                        ++nrio_transfer.retries;
                        if (!snapshot) {
                            nrio_transfer.phase = "Source changed";
                            if (!seek_copy(in,pos) || !chunk_io(in,buf+CHUNK,n,pos,false) ||
                                memcmp(buf,buf+CHUNK,n)) goto done;
                        }
                        nrio_transfer.phase = "Retry read";
                        if (!seek_copy(out,pos) || !chunk_io(out,buf+CHUNK,n,pos,false)) goto done;
                        if (!memcmp(buf,buf+CHUNK,n)) { matched=true; break; }
                        if (attempt+1 == ATTEMPTS) break;
                        if (verify == 2) continue;
                        if (verify) passes = 3;
                        nrio_transfer.phase = "Repair chunk";
                        if (!seek_copy(out,pos) || !chunk_io(out,buf,n,pos,true) ||
                            !sync_copy(out)) goto done;
                    }
                    if (!matched) { nrio_transfer.phase = "Verify mismatch"; goto done; }
                }
            } else {
                nrio_transfer.phase = "Write";
                if (!chunk_io(out,buf,n,pos,true)) goto done;
                if (resume && (pos+n)%CHECKPOINT == 0 && !sync_copy(out)) goto done;
            }
            pos += n;
        }
        if (blank) { result = NRIO_FILE_BLANK_SAVE; goto done; }
        nrio_transfer.phase = "Length changed";
        if ((in >= 0 && read(in,buf,1) != 0) || (verify && read(out,buf,1) != 0)) goto done;
    }
    nrio_transfer.phase = "Close";
    int closed = close(out);
    out = -1;
    if (closed) goto done;
    if (in >= 0) {
        closed = close(in);
        in = -1;
        if (closed) goto done;
    }
    nrio_transfer.phase = "Publish";

    if (exists) {
        /* Keep the old file until the verified copy has its final name.
           libfat won't rename over an existing entry, so remove only our
           reserved empty placeholder first. */
        int oldfd = reserve(dest, "BAK", backup);
        if (oldfd < 0) goto done;
        int closed = close(oldfd);
        int removed = unlink(backup);
        if (closed || removed || rename(dest, backup)) goto done;
        const char *base = strrchr(backup, '/');
        base = base ? base+1 : backup;
        if (rename(temp, dest)) {
            if (rename(backup, dest)) {
                memcpy(nrio_transfer.backup_name,base,sizeof nrio_transfer.backup_name);
                result = NRIO_FILE_RESTORE_FAILED;
            }
            goto done;
        }
        temporary = false;
        if (unlink(backup)) {
            memcpy(nrio_transfer.backup_name,base,sizeof nrio_transfer.backup_name);
            result = NRIO_FILE_OLD_KEPT;
            goto done;
        }
    } else {
        struct stat check;
        if (stat(dest, &check) == 0) { result = NRIO_FILE_EXISTS; goto done; }
        if (errno != ENOENT || rename(temp, dest)) goto done;
        temporary = false;
    }
    result = move && unlink(source) ? NRIO_FILE_SOURCE_KEPT : NRIO_FILE_OK;

done:
#ifdef ARM9
    nrio_observer.count=0;
    if (result==NRIO_FILE_OK || result==NRIO_FILE_SOURCE_KEPT) index_finish(&index,dest);
    index_reset(&index);
#endif
    if (out >= 0) close(out);
    if (in >= 0) close(in);
    if (!temporary && nrio_transfer.retained) {
        unlink(record);
        nrio_transfer.retained = false;
    }
    if (temporary && !nrio_transfer.retained) unlink(temp);
    free(snapshot);
    free(buf);
    return result;
}
