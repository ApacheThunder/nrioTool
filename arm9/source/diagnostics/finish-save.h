#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
bool nrio_review_pending(bool banked,char folder[48],char owner[256]);
bool nrio_finish_reviewed(void);
#ifdef __cplusplus
}
#endif
