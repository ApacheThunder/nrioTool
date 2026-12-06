#ifndef NRIO_CARD_H
#define NRIO_CARD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool InitCartNandReadMode(uint32_t card_type);
// False only for a known foreign cart or an interrupted slot change.
// Includes the legacy default setup if the header cannot be read.
bool nrio_prepare_nand_retry(bool *foreign_cart);
bool nrio_prepare_nand_timing_retry(bool *foreign_cart);
bool nrio_cart_setup_diagnostic(uint32_t card_type, bool omit_final);

struct nrio_nand_setup_trace {
    const char *init_stage;
    uint32_t init_status;
    uint32_t setup_word;
    unsigned setup_step;
};
void nrio_nand_setup_trace(struct nrio_nand_setup_trace *trace, bool stock);
void nrio_nand_setup_trace_clear(void);

#ifdef __cplusplus
}
#endif

#endif
