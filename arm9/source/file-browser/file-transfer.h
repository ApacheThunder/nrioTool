#ifndef NRIO_FILE_TRANSFER_H
#define NRIO_FILE_TRANSFER_H
#include <stdbool.h>
#include <stdint.h>

enum nrio_file_result {
    NRIO_FILE_OK, NRIO_FILE_CANCELLED, NRIO_FILE_EXISTS, NRIO_FILE_FAILED,
    NRIO_FILE_SOURCE_KEPT, NRIO_FILE_OLD_KEPT, NRIO_FILE_RESTORE_FAILED,
    NRIO_FILE_BLANK_SAVE, NRIO_FILE_PENDING_FAILED, NRIO_FILE_PENDING_MOVE
};
typedef bool (*nrio_file_progress)(void *context, bool verifying,
                                  uint64_t complete, uint64_t total);

// Synchronous browser operations expose progress without changing the callback ABI.
struct nrio_transfer_info {
    const char *phase;
    uint64_t offset, resumed, resume_bytes;
    unsigned retries;
    bool retained;
    char backup_name[13]; // Exact 8.3 name when the old destination survives.
};
extern struct nrio_transfer_info nrio_transfer;
extern unsigned nrio_indexed_chunks;

bool nrio_file_valid_name(const char *name);
enum nrio_file_result nrio_file_transfer(const char *source, const char *dest,
                                        bool move, bool replace,
                                        nrio_file_progress progress, void *context);
#endif
