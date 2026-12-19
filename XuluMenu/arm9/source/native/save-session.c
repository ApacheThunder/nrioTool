#include "save-session.h"

#include <string.h>
#ifdef XULU_MENU
#include <nds.h>
#endif

static bool check_buffers(const struct xulu_save_io *io, const uint8_t *a,
                          const uint8_t *b, size_t bytes)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    uintptr_t distance = x < y ? y - x : x - y;
    return io && io->pending && a && b && distance >= bytes &&
           bytes && bytes <= XULU_SAVE_MAX;
}

static bool erased(const uint8_t *data, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        if (data[i] != 0xff) return false;
    return true;
}

enum xulu_save_result xulu_save_begin(const struct xulu_save_io *io,
    uint8_t *saved, uint8_t *verify, size_t bytes)
{
    if (!check_buffers(io, saved, verify, bytes) || !io->read_save ||
        !io->write_sram || !io->read_sram || !io->mark_pending)
        return XULU_SAVE_INVALID;

    bool pending;
    if (!io->pending(io->context, &pending)) return XULU_SAVE_READ_FAILED;
    // Do not overwrite SRAM if it still owns an earlier game's save.
    if (pending) return XULU_SAVE_PENDING;
    if (!io->read_save(io->context, saved, bytes)) return XULU_SAVE_READ_FAILED;

#ifdef XULU_MENU
    if (!isDSiMode() || erased(saved, bytes))
#elif defined(XULU_STANDALONE_TWL)
    // For a populated file, stock XMenu goes straight to the full
    // upload/readback pair. A blank file still needs a live bus check.
    if (erased(saved, bytes))
#endif
    {
        unsigned attempt = 0;
        while (!io->read_sram(io->context, verify, bytes)) {
            if (++attempt == XULU_SAVE_VERIFY_TRIES) return XULU_SAVE_READBACK_FAILED;
        }
        if (!memcmp(verify, saved, bytes))
            return io->mark_pending(io->context) ? XULU_SAVE_OK : XULU_SAVE_COMMIT_FAILED;
    }

    enum xulu_save_result last = XULU_SAVE_UPLOAD_FAILED;
    for (unsigned i = 0; i < XULU_SAVE_VERIFY_TRIES; ++i) {
        // Retry mismatched stripes using the ordinary SRAM write protocol.
        // An incomplete I/O transaction invalidates the previous snapshot.
        bool sent = last == XULU_SAVE_VERIFY_FAILED && io->retry_changed && !erased(verify, bytes)
            ? io->retry_changed(io->context, saved, verify, bytes)
            : io->write_sram(io->context, saved, bytes);
        if (!sent) {
            last = XULU_SAVE_UPLOAD_FAILED;
            continue;
        }
        if (!io->read_sram(io->context, verify, bytes)) {
            last = XULU_SAVE_READBACK_FAILED;
            continue;
        }
        if (memcmp(verify, saved, bytes)) {
            last = XULU_SAVE_VERIFY_FAILED;
            continue;
        }
        return io->mark_pending(io->context) ? XULU_SAVE_OK : XULU_SAVE_COMMIT_FAILED;
    }
    return last;
}

enum xulu_save_result xulu_save_finish(const struct xulu_save_io *io,
    uint8_t *first, uint8_t *second, size_t bytes)
{
    if (!check_buffers(io, first, second, bytes) || !io->read_sram ||
        !io->publish_save || !io->clear_pending) return XULU_SAVE_INVALID;

    bool pending;
    if (!io->pending(io->context, &pending)) return XULU_SAVE_READ_FAILED;
    if (!pending) return XULU_SAVE_OK;
    enum xulu_save_result last = XULU_SAVE_READ_FAILED;
    bool saw_data = false;
    for (unsigned i = 0; i < XULU_SAVE_VERIFY_TRIES; ++i) {
        last = XULU_SAVE_READ_FAILED;
        if (!io->read_sram(io->context, first, bytes)) continue;
        const bool first_blank = erased(first, bytes);
        saw_data |= !first_blank;
        if (!io->read_sram(io->context, second, bytes)) continue;
        const bool blank = first_blank && erased(second, bytes);
        saw_data |= !blank;
        last = XULU_SAVE_VERIFY_FAILED;
        if (memcmp(first, second, bytes)) continue;

        // An all-FF reply can mean an erased save or a cartridge that
        // briefly did not drive the bus. Retry before treating it as
        // blank, and retain ownership if any attempt saw real data.
        if (blank && (saw_data || i + 1 < XULU_SAVE_VERIFY_TRIES)) continue;
        // Keep the journal until the file was checked and replaced successfully.
        if (!io->publish_save(io->context, first, bytes) || !io->clear_pending(io->context))
            return XULU_SAVE_COMMIT_FAILED;
        return XULU_SAVE_OK;
    }
    return last;
}
