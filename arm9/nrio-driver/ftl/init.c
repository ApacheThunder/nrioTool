#include "state.h"
#include "ftl.h"
#include "mapping.h"
#include "../card/bus.h"
#include "geometry.h"


/* Accept a supported NAND ID only after two consecutive matching reads.
 * The geometry then tells us where to look for the on-cart filesystem map. */
bool nrio_ftl_init(u32 mode)
{
    u32 id, previous = 0;
    struct nrio_geometry geometry;
    // Invalidate the previous mount before probing. Zone maps and pending
    // writes are reconstructed from NAND, never inherited from this workspace.
    nrio_sector_capacity = 0;
    nrio_cached_logical_page = ~0u;
    nrio_bus_fault = 0;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (!nrio_read_nand_id(&id) || !nrio_decode_geometry(id, &geometry)) {
            previous = 0;
            continue;
        }
        if (id == previous)
            return nrio_init_nand_geometry(geometry.pages_per_block << 11, geometry.data_blocks,
                                           geometry.reserved_bytes, mode) == 0;
        previous = id;
    }
    return false;
}
