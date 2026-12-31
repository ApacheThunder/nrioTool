#ifndef NRIO_UDISK_SETUP_H
#define NRIO_UDISK_SETUP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum nrio_udisk_setup_action {
    NRIO_UDISK_COPY_MENU,
    NRIO_UDISK_STOCK_MENU,
    NRIO_UDISK_REMOVE_UPDATER,
};

enum nrio_map_status { NRIO_MAP_READY, NRIO_MAP_LEGACY, NRIO_MAP_UNKNOWN, NRIO_MAP_ERROR, NRIO_MAP_CANCEL };
enum nrio_map_status nrio_game_maps(const char *backup_root);
bool nrio_current_menu(void);
bool nrioTool_quick_format(const char *backup_root);
bool nrioTool_full_format(const char *backup_root);
unsigned nrio_pick_format_size(uint32_t sectors, bool full);
enum { NRIO_UDISK_MAP_START = 0x200000, NRIO_UDISK_MAP_SIZE = 0x100000 };

const char *nrioTool_prepare_xmenu_via_udisk(uint32_t *cluster, uint32_t *staged);
void nrioTool_compare_xmenu_map(void);
void nrioTool_udisk_setup(enum nrio_udisk_setup_action action, const char *backup_root);
enum nrio_cart_filesystem {
    NRIO_CART_FS_READY, NRIO_CART_FS_PROBE_FAILED, NRIO_CART_FS_NO_MAP,
};
enum nrio_cart_filesystem nrioTool_check_cart_filesystem(void);
struct nrio_fat_check {
    unsigned markers, rejected, read_errors;
    uint32_t map_address;
};
enum nrio_cart_filesystem nrioTool_check_report_filesystem(struct nrio_fat_check *check);
bool nrioTool_mount_setup_cart(void);
bool nrioTool_mount_report_cart(void);
void nrioTool_unmount_setup_cart(void);

#ifdef __cplusplus
}
#endif

bool nrio_wait_write_keys(void);
bool nrio_udisk_confirm(const char *title, const char *warning, const char *action);
void nrio_udisk_wait_back(void);

#endif
