#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    BANK_BYTES = 0x40000,
    BANK_SAVE_BYTES = 0x80000,
    BANK_PAGE = 2048,
    BANK_CHUNK = 0x4000,
    BANK_FIRST = 0x400000,
    BANK_LIMIT = 0x600000
};
#ifndef XULU_BANK_ROOT
#define XULU_BANK_ROOT "fat:/dsystem/"
#endif
#define BANK_OVERLAY XULU_BANK_ROOT "system.sdb"
struct bank_pair {
    uint32_t addr[2], pages;
};
enum bank_state { BANK_INVALID, BANK_ERASED, BANK_DATA };
struct bank_device {
    uint32_t pages, data_base, table;
    bool (*read)(uint32_t address, uint8_t *data, uint8_t *spare);
    bool (*erase)(uint32_t address);
    bool (*program)(uint32_t address, const uint8_t *data, const uint8_t *spare);
};

bool bank_open(struct bank_device *dev);
bool bank_layout(const struct bank_device *dev, const struct bank_pair *pair);
bool bank_lookup(const struct bank_device *dev, struct bank_pair *pair);
enum bank_state bank_read(const struct bank_device *dev, const struct bank_pair *pair,
                          unsigned index, uint8_t *data);
#ifdef XULU_BRIDGE
#define bank_read_save bank_read
#else
// Launch and pending-save reads only. Keep diagnostics and write verification strict.
enum bank_state bank_read_save(const struct bank_device *dev, const struct bank_pair *pair,
                               unsigned index, uint8_t *data);
#endif
bool bank_restore(const struct bank_device *dev, const struct bank_pair *pair, const uint8_t *save,
                  uint8_t *verify);
bool bank_verify_worker(void);
enum bank_patch_result { BANK_PATCH_ERROR, BANK_PATCH_MISS, BANK_PATCH_READY };
enum bank_patch_result bank_try_patch(uint8_t image[BANK_BYTES], const struct bank_pair *pair);
bool bank_patch(uint8_t image[BANK_BYTES], const struct bank_pair *pair);
bool bank_overlay_map(uint32_t *rom, unsigned count, uint32_t offset, const uint32_t *overlay,
                      unsigned overlay_count, unsigned mask);
