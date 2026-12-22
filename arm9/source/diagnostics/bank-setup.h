#pragma once
#include "../../../XuluMenu/arm9/source/native/banked.h"
#include <stddef.h>

enum {
    SETUP_PAGE = BANK_PAGE + 64,
    SETUP_BANK = 128 * SETUP_PAGE,
    SETUP_REGION = 8 * SETUP_BANK,
    SETUP_DB_MAX = BANK_BYTES - 16
};
enum registration { UNREGISTERED, REGISTERED, CONFLICT };

struct bank_plan {
    struct bank_pair pair;
    uint32_t data_base, table;
    unsigned blank;
};
typedef void (*bank_progress_fn)(const char *step, unsigned index);

enum registration bank_registration(const struct bank_device *, const uint8_t *, size_t,
                                    struct bank_pair *);
bool bank_geometry_ok(const struct bank_device *);
bool bank_capture_region(const struct bank_device *, uint8_t *image, bool compare,
                         bank_progress_fn);
bool bank_plan_empty(const struct bank_device *, const uint8_t *image, struct bank_plan *);
bool bank_verify_region(const struct bank_device *, const struct bank_plan *, const uint8_t *,
                        bank_progress_fn);
bool bank_qualify_empty(const struct bank_device *, const struct bank_plan *,
                        const uint8_t *pattern, uint8_t *work, bank_progress_fn);
bool bank_pair_check(const struct bank_device *, const struct bank_pair *,
                     enum bank_state states[2], uint8_t *work);
bool nrio_bank_page(uint32_t, uint8_t *, uint8_t *);
void nrio_bank_menu(void);

struct bank_job {
    struct bank_plan plan;
    enum bank_state states[2];
    uint8_t *db, *image, *pattern, *work;
    size_t bytes;
    bool starter;
    char backup[32];
};
const char *bank_inspect(const struct bank_device *d, struct bank_job *job,
                         bank_progress_fn progress);
bool bank_backup(struct bank_job *job);
bool bank_verify_install(const struct bank_device *d, struct bank_job *job);
const char *bank_install(const struct bank_device *d, struct bank_job *job,
                         bank_progress_fn progress);
void bank_job_free(struct bank_job *job);
