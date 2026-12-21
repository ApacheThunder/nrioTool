#ifndef NRIO_BOOT_IDENTITY_H
#define NRIO_BOOT_IDENTITY_H

#include <stdbool.h>
#include <stdint.h>
#include "udisk/menu/udisk-upgrade-check.h"

struct nrio_boot_rom;
// Check Cart label only. Never promote a compact ROM to a writable firmware kind.
const char *nrio_legacy_xulu_label(nrio_read_nand_sector read, void *context,
                                   uint32_t sectors, const struct nrio_boot_rom *rom);

// Diagnostic comparison only. No flash operations or installer decisions.
const char *nrio_compare_udisk_dump(nrio_read_nand_sector read, void *context,
                                    uint32_t sectors, const char *path);

struct nrio_gao_identity {
    uint8_t save_pair[2], trailer;
    /* Argument to the traced PC writer. 3 also represents its default. */
    unsigned writer_selector;
};

/* Diagnostic information from the raw NAND prefix, never a geometry hint. */
bool nrio_gao_identity(const uint8_t sector[512], struct nrio_gao_identity *identity);

// Matches the device descriptor shape used by the archived NRIO safe modes.
bool nrio_safe_usb_pid(const uint8_t data[18], uint16_t *pid);

#endif
