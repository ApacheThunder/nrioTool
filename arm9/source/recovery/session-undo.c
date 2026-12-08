#include "session-undo.h"
#include "region-recovery.h"
#include <stddef.h>
#include <string.h>

static const char undo_magic[8] = "NRIOUND1";

void nrio_undo_seal(struct nrio_undo_manifest *m)
{
    memcpy(m->magic, undo_magic, sizeof(m->magic));
    m->crc = nrio_update_crc32(UINT32_MAX, (const uint8_t *)m, offsetof(struct nrio_undo_manifest, crc));
}

bool nrio_undo_valid(const struct nrio_undo_manifest *m, uint32_t nand_id,
                     uint32_t sectors, uint32_t pages)
{
    if (memcmp(m->magic, undo_magic, sizeof(m->magic)) ||
        m->nand_id != nand_id || m->sectors != sectors || m->pages != pages ||
        (pages != 64 && pages != 128) || sectors < 0x140000 / 512 ||
        m->crc != nrio_update_crc32(UINT32_MAX, (const uint8_t *)m, offsetof(struct nrio_undo_manifest, crc)))
        return false;
    uint32_t i = 0;
    for (uint32_t lba = 0x80000 / 512; lba < 0x140000 / 512; lba += pages * 4)
        if (m->blocks[i++].lba != lba) return false;
    if (m->blocks[i++].lba != 0x40000 / 512) return false;
    if (pages == 64 && m->blocks[i++].lba != 0x20000 / 512) return false;
    return m->count == i + 1 && m->blocks[i].lba == 0;
}
