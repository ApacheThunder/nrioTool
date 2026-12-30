#ifndef XULU_TWL_LAUNCH_H
#define XULU_TWL_LAUNCH_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool xulu_mount_twl_cart(void);
bool xulu_browser_writes(bool enable);
bool xulu_finish_twl_save(void);
const char *xulu_twl_mount_error(void);
enum xulu_twl_result { XULU_TWL_FAILED, XULU_TWL_CANCELLED, XULU_TWL_OFFER_DS };
enum xulu_twl_result xulu_launch_twl_homebrew(const char *path, bool force_ds, unsigned argc, const char **argv);
enum xulu_twl_result xulu_launch_twl(const char *path, bool enhanced);

#ifdef __cplusplus
}
#endif

#endif
