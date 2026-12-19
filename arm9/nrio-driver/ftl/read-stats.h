#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Counters cover one File Browser session on the linked NRIO driver.
struct nrio_read_stats {
    uint32_t checked, corrected, code_bits, retries, failed;
};
extern struct nrio_read_stats nrio_reads;
#ifdef __cplusplus
}
#endif
