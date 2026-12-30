#ifndef NRIO_TOOL_REGION_RECOVERY_H
#define NRIO_TOOL_REGION_RECOVERY_H

#include <stddef.h>

#include "recovery_nand/recovery.h"

enum nrio_boot_kind {
    NRIO_BOOT_READ_ERROR,
    NRIO_BOOT_SKIPPED,
    NRIO_BOOT_UNKNOWN,
    NRIO_BOOT_STOCK,
    NRIO_BOOT_PATCHED,
    NRIO_BOOT_UDISK,
    NRIO_BOOT_COMPACT,
    NRIO_BOOT_ERASED,
    NRIO_BOOT_XULU,
    NRIO_BOOT_DIRECT_DS,
};

// Internal classification only. Never write this value to NAND or shared RAM.
#define NRIO_HANDOFF_DUAL UINT32_C(0x4455414c)

struct nrio_boot_rom {
    enum nrio_boot_kind kind;
    uint32_t address, arm7_address, handoff, size;
};

struct nrio_boot_rom nrio_inspect_boot(uint32_t table, uint32_t sectors);
struct nrio_boot_rom nrio_inspect_primary_route(uint32_t sectors);
bool nrio_boot_tail_layout(const uint8_t *header, struct nrio_boot_rom boot);
struct nrio_safe_mode_identity {
    uint32_t arm9_crc;
    uint16_t usb_pid, other_pid;
    unsigned usb_descriptors;
    bool usb_pid_mismatch;
};

bool nrio_safe_mode_identity(uint32_t sectors, const struct nrio_boot_rom *rom,
                             struct nrio_safe_mode_identity *identity);
const char *nrio_boot_kind_name(enum nrio_boot_kind kind);
enum nrio_setup_target {
    NRIO_SETUP_UNKNOWN, NRIO_SETUP_PATCH, NRIO_SETUP_STOCK, NRIO_SETUP_LINKER,
    NRIO_SETUP_FORMAT, NRIO_SETUP_MOUNTED
};
// Read-only recommendation. Installers always repeat their own checks.
enum nrio_setup_target nrio_setup_target_for(const struct nrio_raw_info *info);

bool nrio_install_region(const char *root, const struct nrio_raw_info *info,
                         void *snapshot, bool udisk, bool bios);
bool nrio_install_unmapped_linker(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot);
struct nrio_disk_review;
bool nrio_reviewed_xuludisk(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot,
                             struct nrio_disk_review *review, bool preview, bool missing);
bool nrio_manage_xuludisk(const char *root, const struct nrio_raw_info *info,
                          uint8_t *snapshot, bool preview);
void nrio_install_custom_udisk(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot);
bool nrio_convert_direct_boot(const char *root, const struct nrio_raw_info *info, uint8_t *snapshot, bool preview);
void nrio_restore_conversion(const char *root, unsigned index, const struct nrio_raw_info *info, uint8_t *snapshot);
typedef bool (*nrio_block0_saver)(const char *root, const struct nrio_raw_info *info,
                                 const uint8_t *records);
void nrio_bypass_safe_mode(const char *root, const struct nrio_raw_info *info,
                           uint8_t *snapshot, nrio_block0_saver save);
void nrio_region_screen(const char *heading);
// Keep the console diagnostics visible while the lower screen shows the
// action, backup path and controls. Host replays have no graphics hardware.
#if defined(ARM9) || defined(NRIO_TEST_DISK_PANEL)
void nrio_disk_panel(const char *title, const char *text, bool final);
#else
static inline void nrio_disk_panel(const char *title, const char *text, bool final)
{
    (void)title;
    (void)text;
    (void)final;
}
#endif
bool nrio_confirm_write(void);
bool nrio_confirm_padding_erase(void);
void nrio_show_write_error(void);
void nrio_format_write_error(char *message, size_t size, const struct nrio_raw_write_error *error);
uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *data, size_t size);

#endif
