#include "diagnostics/check-cart-next.h"
#include <assert.h>

int main(void)
{
    struct nrio_check_cart_findings f = {.known_header = true, .known_firmware = true};
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_NONE);
    f.independent_storage = true;
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_NONE); // ambiguous FAT/map failure
    f.no_map_cleanly = true;
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_FORMAT);
    f.direct_game = true;
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_CONVERT);
    f.unstable_tail = true;
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_PADDING);
    f.direct_game = f.no_map_cleanly = f.unstable_tail = false;
    f.fat_mounted = f.menu_files_missing = true;
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_MENU_FILES);
    f.autorun = true;
    assert(nrio_check_cart_next(f) == NRIO_FOLLOWUP_NONE);
    f.guide_available=true;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_MANUAL);
    f.autorun=false;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_READY);
    f.known_header=false;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_MANUAL);
    f.known_header=true;
    f.fat_mounted=false;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_MANUAL);
    f.no_map_cleanly=true;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_GUIDE);
    f.read_error=true;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_MANUAL);
    f.independent_storage=false;
    assert(nrio_check_cart_next(f)==NRIO_FOLLOWUP_NONE);
}
