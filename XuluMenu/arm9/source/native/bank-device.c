#include "banked.h"
#include <nds.h>
#include "../../nrio-driver/ftl/state.h"
#include "../../nrio-driver/card/bus.h"
#include "../../nrio-driver/nand/page.h"
#include "../../nrio-driver/dldi/iointerface.h"

static bool read_page(uint32_t address, uint8_t *data, uint8_t *spare)
{
    nrio_cached_logical_page = UINT32_MAX;
    nrio_set_nand_address(address);
    nrio_read_nand_spare((u32 *)spare);
    for (unsigned i = 0; i < 4 && !nrio_bus_fault; ++i)
        nrio_read_nand_sector((u32 *)data + 128 * i, i);
    return !nrio_bus_fault;
}

#ifndef XULU_BANK_CHECK
static bool erase_block(uint32_t address)
{
    if (address < BANK_FIRST || address >= BANK_LIMIT || nrio_bus_fault)
        return false;
    nrio_cached_logical_page = UINT32_MAX;
    nrio_set_nand_address(address);
    nrio_erase_nand_block();
    return !nrio_bus_fault && nrio_decode_nand_status() == 0;
}

static bool program_page(uint32_t address, const uint8_t *data, const uint8_t *spare)
{
    if (address < BANK_FIRST || address >= BANK_LIMIT || nrio_bus_fault)
        return false;
    nrio_cached_logical_page = UINT32_MAX;
    nrio_set_nand_address(address);
    for (unsigned i = 0; i < 4 && !nrio_bus_fault; ++i)
        nrio_write_nand_sector_raw(data + 512 * i, i);
    nrio_finish_nand_write((const u32 *)spare);
    return !nrio_bus_fault && nrio_decode_nand_status() == 0;
}

#endif

bool bank_open(struct bank_device *dev)
{
    // DS libfat mounts its own driver. DSi libfat already owns the linked one.
    if (!isDSiMode() && !DLDI_Startup())
        return false;
    if (nrio_bus_fault || !nrio_sector_capacity)
        return false;
    *dev = (struct bank_device){nrio_pages_per_block,
                                nrio_nand_data_base,
                                nrio_block_table_address,
                                read_page,
#ifdef XULU_BANK_CHECK
                                NULL,
                                NULL
#else
                                erase_block,
                                program_page
#endif
    };
    return true;
}
