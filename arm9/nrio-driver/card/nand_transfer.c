#include "../ftl/state.h"
#include "bus.h"
#include "nand_ecc.h"
#include "fifo.h"

#define WAIT_FOR_WRITE_WORD() do { if (!nrio_wait_card_data()) return; } while (0)

static inline u32 read_fifo_word(void)
{
    if (!nrio_wait_card_data()) return 0;
    return REG_CARD_DATA_RD;
}

/* Outgoing FIFO words start one byte into an unaligned input stream. */
static inline u32 load_word(const u8 **address)
{
    const u8 *p = *address;
    u32 word = *p++;
    word |= (u32)*p++ << 8;
    word |= (u32)*p++ << 16;
    word |= (u32)*p++ << 24;
    *address = p;
    return word;
}

/* Return a sector and the ECC computed from its data. The page layer
 * compares that ECC against the stored spare bytes when it needs to. */
void nrio_read_nand_sector_with_ecc(u8 *buffer, u32 sector, u8 *ecc)
{
    nrio_send_nand_command(0x05);
    nrio_command_52(sector << 9);
    nrio_send_nand_command(0xe0);
    if (nrio_bus_fault) return;
    REG_CARD_COMMAND[0] = 0xd0;
    REG_CARD_COMMAND[1] = 0;
    REG_ROMCTRL = 0xa1000000;

    if (nrio_fifo_read((u32 *)buffer)) nrio_fifo_ecc(buffer, ecc);
}

/* Sector zero opens the page program. Later sectors continue the stream,
 * and the page layer sends spare metadata and confirms it separately. */
void nrio_write_nand_sector_with_ecc(const u8 *buffer, u32 sector, u8 *ecc)
{
    if ((nrio_nand_address & 0xfffc0000u) == 0) {
        return;
    }
    if (sector == 0) {
        nrio_send_nand_command(0x80);
        nrio_command_55(0);
    }

    if (nrio_bus_fault) return;
    const u8 *input = buffer;
    REG_CARD_COMMAND[0] = 0xd3;
    REG_CARD_COMMAND[1] = 0;
    REG_CARD_COMMAND[7] = *input++;
    REG_ROMCTRL = 0xe1000008;

    if (nrio_fifo_write(buffer)) nrio_fifo_ecc(buffer, ecc);
}
