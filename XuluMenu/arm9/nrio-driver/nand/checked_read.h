#ifndef NRIO_CHECKED_READ_H
#define NRIO_CHECKED_READ_H
#include <stddef.h>
#include "page.h"
#include "../card/fifo.h"

static inline bool nrio_same_code(const u8 *a, const u8 *b)
{
    return a[0]==b[0] && a[1]==b[1] && a[2]==b[2];
}

// The three ECC copies are 24-bit values. Never assemble a code out
// of three different copies. Status 4 means there was no majority.
static inline int nrio_check_sector(u8 *data, const u8 *spare)
{
    const u8 *a=spare+4, *b=spare+8, *c=spare+12;
    const u8 *code=nrio_same_code(a,b) || nrio_same_code(a,c) ? a :
                   nrio_same_code(b,c) ? b : NULL;
    if (!code) return 4;
    u8 actual[3];
    nrio_fifo_ecc(data,actual);
    int status=nrio_correct_ecc(code,actual,data);
    if (status==1) {
        nrio_fifo_ecc(data,actual);
        if (!nrio_same_code(actual,code)) return 3;
    }
    return status;
}

#endif
