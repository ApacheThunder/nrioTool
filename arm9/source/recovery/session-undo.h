#ifndef NRIO_SESSION_UNDO_H
#define NRIO_SESSION_UNDO_H

#include <stdbool.h>
#include <stdint.h>

enum { NRIO_UNDO_MAX_BLOCKS = 9 };

struct nrio_undo_block {
    uint32_t lba, before, after;
};

/* Little-endian records. Only the fixed direct-boot conversion layout
   is eligible. The last word is a CRC over everything preceding it. */
struct nrio_undo_manifest {
    char magic[8];
    uint32_t nand_id, sectors, pages, count;
    struct nrio_undo_block blocks[NRIO_UNDO_MAX_BLOCKS];
    uint32_t crc;
};

void nrio_undo_seal(struct nrio_undo_manifest *manifest);
bool nrio_undo_valid(const struct nrio_undo_manifest *manifest, uint32_t nand_id,
                     uint32_t sectors, uint32_t pages);

enum nrio_undo_match { NRIO_UNDO_UNKNOWN, NRIO_UNDO_UNCHANGED, NRIO_UNDO_RESTORE };

static inline enum nrio_undo_match nrio_undo_match(uint32_t live, struct nrio_undo_block block)
{
    return live == block.before ? NRIO_UNDO_UNCHANGED :
           live == block.after ? NRIO_UNDO_RESTORE : NRIO_UNDO_UNKNOWN;
}
#endif
