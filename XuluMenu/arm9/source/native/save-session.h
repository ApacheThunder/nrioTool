#ifndef XULU_SAVE_SESSION_H
#define XULU_SAVE_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { XULU_SAVE_MAX = 0x80000, XULU_SAVE_VERIFY_TRIES = 3 };

enum xulu_save_result {
    XULU_SAVE_OK, XULU_SAVE_INVALID, XULU_SAVE_PENDING, XULU_SAVE_READ_FAILED,
    XULU_SAVE_VERIFY_FAILED, XULU_SAVE_COMMIT_FAILED,
    XULU_SAVE_UPLOAD_FAILED, XULU_SAVE_READBACK_FAILED
};

/* The caller owns the selected game's path and save type. The context
   binds journal and file operations to that same game and cart. */
struct xulu_save_io {
    void *context;
    bool (*pending)(void *, bool *exists);
    bool (*read_save)(void *, void *, size_t);
    bool (*write_sram)(void *, const void *, size_t);
    bool (*read_sram)(void *, void *, size_t);
    bool (*mark_pending)(void *);
    bool (*publish_save)(void *, const void *, size_t); // Durable replacement.
    bool (*clear_pending)(void *);
    bool (*retry_changed)(void *, const void *wanted, const void *actual, size_t);
};

enum xulu_save_result xulu_save_begin(const struct xulu_save_io *,
    uint8_t *saved, uint8_t *verify, size_t bytes);
enum xulu_save_result xulu_save_finish(const struct xulu_save_io *,
    uint8_t *first, uint8_t *second, size_t bytes);

#endif
