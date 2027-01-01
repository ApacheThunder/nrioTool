#ifndef XULU_NATIVE_LAUNCH_H
#define XULU_NATIVE_LAUNCH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
bool xulu_stock_browser_init(void);
enum xulu_slot1_init { XULU_SLOT1_INIT_SKIPPED, XULU_SLOT1_INIT_OK, XULU_SLOT1_INIT_FAILED };
enum xulu_slot1_init xulu_stock_slot1_init(bool from_nand);
bool xulu_stock_stage1_commands(uint32_t setup_word);
bool xulu_mount_ds_cart(void);
bool xulu_finish_pending_native_save(void);
enum xulu_stage_result { XULU_STAGE_ERROR, XULU_STAGE_READY, XULU_STAGE_CANCELLED };
bool xulu_confirm_unpatched(void);
enum xulu_stage_result xulu_prepare_retail_save(const char *path, unsigned save_type, bool enhanced, unsigned *overlay);
bool xulu_check_nand_id(uint32_t expected);
bool xulu_select_twl_rom_map(const char *path, uint32_t bytes, unsigned save_type,
                             bool enhanced, unsigned overlay, uint32_t *selected);
enum xulu_stage_result xulu_homebrew_save(const char *path, unsigned long size);
void xulu_launch_homebrew(const char *path, int argc, const char **argv);
void xulu_launch_native_game(const char *path);
#ifdef __cplusplus
}
#endif

#endif
