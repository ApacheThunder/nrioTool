#pragma once
#include "../../common/ar.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { AR_ITEMS=1024, AR_POOL=8192 };
struct ar_item {
    char title[64], group[48], note[80];
    uint16_t start, length, exclusive;
    bool enabled, supported;
    uint16_t folder;
    const char *reason;
};
struct ar_catalog {
    unsigned count, used;
    struct ar_item item[AR_ITEMS];
    struct ar_line pool[AR_POOL];
};
const char *ar_catalog_open(const char *rom, struct ar_catalog *cat);
const char *ar_save_choices(const char *rom, const struct ar_catalog *cat);
bool ar_runtime_data(const char *rom, const uint8_t *payload, unsigned bytes);
const char *ar_prepare(const char *rom);
void ar_toggle(struct ar_catalog *cat, unsigned index);
unsigned ar_total(const struct ar_catalog *cat);
#ifdef __cplusplus
}
#endif
