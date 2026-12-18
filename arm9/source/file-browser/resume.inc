// One browser transfer runs at a time. Only a matching pair created by
// this copier may be reused. Never adopt an arbitrary existing TMP file.
struct nrio_transfer_info nrio_transfer;

enum { ATTEMPTS = 4, CHECKPOINT = 1024 * 1024 };

static int resume_open(const char *source, const char *dest, uint64_t total,
                       char *part, char *record, uint8_t *buf, uint64_t *existing)
{
    uint32_t key = 2166136261u;
    int n = snprintf((char *)buf, CHUNK, "NRIO-COPY-1\n%lu\n%s\n%s\n",
                     (unsigned long)total, source, dest);
    if (n <= 0 || n >= CHUNK || strchr(source,'\n') || strchr(dest,'\n')) return -1;
    for (int i = 0; i < n; ++i) key = (key ^ buf[i]) * 16777619u;
    int prefix = (int)(strrchr(dest, '/') - dest + 1);
    for (unsigned slot = 0; slot < 16; ++slot) {
        int len = snprintf(part, PATH_BYTES, "%.*sR%07lX.PRT", prefix, dest,
                           (unsigned long)((key+slot) & 0xfffffff));
        if (len < 4 || len >= PATH_BYTES) return -1;
        memcpy(record, part, len+1);
        memcpy(record+len-3, "RSM", 3);
        if (!strcasecmp(dest, part) || !strcasecmp(dest, record)) continue;
        int info = open(record, O_RDONLY);
        if (info >= 0) {
            bool owned = read(info, buf+CHUNK, n+1) == n && !memcmp(buf,buf+CHUNK,n);
            if (close(info)) return -1;
            if (!owned) continue;
            struct stat st;
            if (stat(part, &st)) {
                if (errno == ENOENT) continue;
                return -1;
            }
            if (!S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > total)
                continue;
            *existing = st.st_size;
            return open(part, O_RDWR);
        }
        if (errno != ENOENT) return -1;
        int fd = open(part, O_RDWR|O_CREAT|O_EXCL, 0666);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return -1;
        }
        info = open(record, O_WRONLY|O_CREAT|O_EXCL, 0666);
        if (info >= 0) {
            bool saved = write(info, buf, n) == n && fsync(info) == 0;
            if (!close(info) && saved) return fd;
            unlink(record);
        }
        close(fd);
        unlink(part);
        return -1;
    }
    return -1;
}

// A failed syscall may have advanced the file cursor. Reposition before
// retrying. Do not reopen the device or bypass a latched bus fault.
static bool chunk_io(int fd, uint8_t *buf, size_t n, off_t pos, bool writing)
{
    for (unsigned attempt=0; attempt<ATTEMPTS; ++attempt) {
        if (attempt) {
            ++nrio_transfer.retries;
            if (lseek(fd,pos,SEEK_SET) != pos) continue;
        }
        ssize_t actual = writing ? write(fd,buf,n) : read(fd,buf,n);
        if (actual == (ssize_t)n) return true;
        if (actual < 0 && (errno == ENOSPC || errno == EROFS)) break;
    }
    return false;
}

static bool sync_copy(int fd)
{
    nrio_transfer.phase = "Sync";
    for (unsigned i=0; i<ATTEMPTS; ++i) {
        if (i) ++nrio_transfer.retries;
        if (!fsync(fd)) return true;
    }
    return false;
}

static bool seek_copy(int fd, off_t pos)
{
    return lseek(fd,pos,SEEK_SET) == pos;
}
