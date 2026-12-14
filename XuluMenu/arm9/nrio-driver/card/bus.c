#include "../ftl/state.h"
#include "bus.h"
#include "fifo.h"

/* Bound both Slot-1 polling and NAND-ready polling. These are loop budgets,
 * not calibrated timeouts. A transfer ending early also counts as a fault. */
// Stock XMenu uses bit 27 on raw map transfers. Keep it local to
// the app's map scope, never to NAND ID probing or normal FAT I/O.
static u32 map_transfer_flags;
void nrio_use_stock_map_transfers(bool enabled)
{
    map_transfer_flags = enabled ? 0x08000000u : 0;
}

enum { CARD_POLL_LIMIT = 1 << 20, NAND_READY_LIMIT = 8192 };

static bool wait_card_data(u32 *remaining)
{
    if (nrio_bus_fault) return false;
    while (*remaining) {
        --*remaining;
        u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) return true;
        if (!(status & (u32)CARD_BUSY)) break;
    }
    nrio_latch_bus_fault();
    return false;
}

bool nrio_wait_card_data(void)
{
    u32 budget = CARD_POLL_LIMIT;
    return wait_card_data(&budget);
}

bool nrio_wait_card_idle(void)
{
    if (nrio_bus_fault) return false;
    for (u32 n = 0; n < CARD_POLL_LIMIT; ++n)
        if (!(REG_ROMCTRL & (u32)CARD_BUSY)) return true;
    nrio_latch_bus_fault();
    return false;
}

/* NRIO sends NAND opcodes through the Slot-1 ROM command registers.
 * The CR1 high byte enables the card interface and completion IRQ.
 */
static inline u32 read_reply(void)
{
    if (!nrio_wait_card_data()) return 0;
    return REG_CARD_DATA_RD;
}

u32 nrio_card_probe(void)
{
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = 0x66;
    REG_ROMCTRL = 0xa7586000;
    return read_reply();
}

u32 nrio_command_b7(u32 address)
{
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = 0xb7;
    REG_CARD_COMMAND[1] = (u8)(address >> 24);
    REG_CARD_COMMAND[2] = (u8)(address >> 16);
    REG_CARD_COMMAND[3] = (u8)(address >> 8);
    REG_CARD_COMMAND[4] = (u8)address;
    REG_CARD_COMMAND[5] = 0;
    REG_CARD_COMMAND[6] = 0;
    REG_CARD_COMMAND[7] = 0;
    REG_ROMCTRL = 0xa7000000;
    return read_reply();
}

u32 nrio_command_87(u32 address, u16 value)
{
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = 0x87;
    REG_CARD_COMMAND[1] = (u8)(address >> 24);
    REG_CARD_COMMAND[2] = (u8)(address >> 16);
    REG_CARD_COMMAND[3] = (u8)(address >> 8);
    REG_CARD_COMMAND[4] = (u8)address;
    REG_CARD_COMMAND[5] = (u8)(value >> 8);
    REG_CARD_COMMAND[6] = (u8)value;
    REG_CARD_COMMAND[7] = 0;
    REG_ROMCTRL = 0xa7000000;
    return read_reply();
}

u32 nrio_read_reply(u8 command, u32 address, u16 value)
{
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = command;
    REG_CARD_COMMAND[1] = (u8)(address >> 24);
    REG_CARD_COMMAND[2] = (u8)(address >> 16);
    REG_CARD_COMMAND[3] = (u8)(address >> 8);
    REG_CARD_COMMAND[4] = (u8)address;
    REG_CARD_COMMAND[5] = (u8)(value >> 8);
    REG_CARD_COMMAND[6] = (u8)value;
    REG_CARD_COMMAND[7] = 0;
    REG_ROMCTRL = 0xa7000000;
    return read_reply();
}

void nrio_read_command(u8 b0, u8 b1, u8 b2, u8 b3, u8 b4,
                                    u8 b5, u8 b6, u8 b7, u32 *output, u8 length)
{
    u32 flags = length == 4 ? 0xa7180000 : 0xa1180000;
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = b0;
    REG_CARD_COMMAND[1] = b1;
    REG_CARD_COMMAND[2] = b2;
    REG_CARD_COMMAND[3] = b3;
    REG_CARD_COMMAND[4] = b4;
    REG_CARD_COMMAND[5] = b5;
    REG_CARD_COMMAND[6] = b6;
    REG_CARD_COMMAND[7] = b7;
    REG_ROMCTRL = flags;
    for (unsigned i = 0; i < (length == 4 ? 1u : 128u); ++i) {
        if (!nrio_wait_card_data()) return;
        *output++ = REG_CARD_DATA_RD;
    }
    (void)nrio_wait_card_idle();
}

/* Probe during startup without latching a failed attempt. The caller retries
 * and requires a stable ID before accepting the chip. */
static bool probe_word(u8 b0, u8 b1, u8 b2, u32 *out)
{
    enum { LIMIT = 1 << 20 };
    for (u32 n = 0; REG_ROMCTRL & (u32)CARD_BUSY; ++n)
        if (n == LIMIT) return false;
    REG_AUXSPICNTH = CARD_SPICNTH_ENABLE | CARD_SPICNTH_IRQ;
    REG_CARD_COMMAND[0] = b0;
    REG_CARD_COMMAND[1] = b1;
    REG_CARD_COMMAND[2] = b2;
    for (unsigned i = 3; i < 8; ++i) REG_CARD_COMMAND[i] = 0;
    REG_ROMCTRL = 0xa7180000;
    bool received = false;
    for (u32 n = 0; n < LIMIT; ++n) {
        u32 status = REG_ROMCTRL;
        if (status & CARD_DATA_READY) {
            *out = REG_CARD_DATA_RD;
            received = true;
        }
        if (!(status & (u32)CARD_BUSY)) return received;
    }
    return false;
}

int nrio_read_nand_id(u32 *output)
{
    return probe_word(0xd1, 0x61, 0x90, output) &&
           probe_word(0xd1, 0x51, 0, output) &&
           probe_word(0xd0, 0, 0, output);
}

u32 nrio_command64(u32 first, u32 second)
{
    if (nrio_bus_fault) return 0;
    REG_CARD_COMMAND[0] = (u8)(first >> 24);
    REG_CARD_COMMAND[1] = (u8)(first >> 16);
    REG_CARD_COMMAND[2] = (u8)(first >> 8);
    REG_CARD_COMMAND[3] = (u8)first;
    REG_CARD_COMMAND[4] = (u8)(second >> 24);
    REG_CARD_COMMAND[5] = (u8)(second >> 16);
    REG_CARD_COMMAND[6] = (u8)(second >> 8);
    REG_CARD_COMMAND[7] = (u8)second;
    REG_ROMCTRL = 0xa7000000 | map_transfer_flags;
    return read_reply();
}

/* The D1 address frame sends its address least-significant byte first.
 * Some operations use the extra byte for row bits. */
void nrio_command_address(u8 command, u32 address, u8 extra)
{
    if (nrio_bus_fault) return;
    REG_CARD_COMMAND[0] = 0xd1;
    REG_CARD_COMMAND[1] = command;
    REG_CARD_COMMAND[2] = (u8)address;
    REG_CARD_COMMAND[3] = (u8)(address >> 8);
    REG_CARD_COMMAND[4] = (u8)(address >> 16);
    REG_CARD_COMMAND[5] = (u8)(address >> 24);
    REG_CARD_COMMAND[6] = extra;
    REG_ROMCTRL = 0xb7000001 | map_transfer_flags;
    (void)read_reply();
}

/* D1 61 prefixes a raw NAND opcode in the command frame. */
void nrio_send_nand_command(u32 command)
{
    nrio_command64(0xd1610000 | (command << 8), 0);
}

/* C2 returns one ready bit in each byte of the card FIFO word. */
void nrio_wait_nand(void)
{
    if (nrio_bus_fault) return;
    u32 budget = CARD_POLL_LIMIT;
    REG_CARD_COMMAND[0] = 0xc2;
    for (unsigned i = 0; i < NAND_READY_LIMIT; ++i) {
        REG_ROMCTRL = 0xa7000000 | map_transfer_flags;
        if (!wait_card_data(&budget)) return;
        if ((REG_CARD_DATA_RD & 0x80808080u) == 0x80808080u) return;
    }
    nrio_latch_bus_fault();
}

void nrio_command_52(u32 address)
{
    nrio_command_address(0x52, address, 0);
}

/* Preserve the column bits and carry the high row bits in the extra byte. */
void nrio_command_55(u32 page_count)
{
    u32 address = nrio_nand_address;
    u32 params = (address & 0x7ff) | ((address & 0xfffff800) << 5) | (page_count << 11);
    nrio_command_address(0x55, params, address >> 27);
}

void nrio_command_53(void)
{
    nrio_command_address(0x53, nrio_nand_address >> 11, 0);
}

u8 nrio_read_status(void)
{
    nrio_command64(0xd1617000, 0);
    return nrio_command64(0xd0000000, 0);
}
static inline void begin_nand_data_read(void)
{
    REG_CARD_COMMAND[0] = 0xd0;
    REG_CARD_COMMAND[1] = 0;
}

/* Select the spare area of the page, then read its 16 words. Subsequent
 * sector reads can switch columns in the same selected page. */
void nrio_read_nand_spare(u32 *output)
{
    nrio_send_nand_command(0x00);
    nrio_command_55(1);
    nrio_send_nand_command(0x30);
    nrio_wait_nand();
    if (nrio_bus_fault) return;

    begin_nand_data_read();
    u32 *last = output + 15;
    do {
        REG_ROMCTRL = 0xa7000000 | map_transfer_flags;
        *output = read_reply();
        if (nrio_bus_fault) return;
    } while (output++ != last);
}

void nrio_read_nand_sector(u32 *output, u32 sector_in_page)
{
    nrio_send_nand_command(0x05);
    nrio_command_52(sector_in_page << 9);
    nrio_send_nand_command(0xe0);
    if (nrio_bus_fault) return;

    begin_nand_data_read();
    REG_ROMCTRL = 0xa1000000 | map_transfer_flags;
    nrio_fifo_read(output);
}

/* Do not erase addresses below 0x40000 with this driver. */
void nrio_erase_nand_block(void)
{
    if ((nrio_nand_address & 0xfffc0000u) != 0) {
        nrio_send_nand_command(0x60);
        nrio_command_53();
        nrio_send_nand_command(0xd0);
        nrio_wait_nand();
    }
}

static inline u32 load_le32_and_advance(const u8 **address)
{
    const u8 *byte = *address;
    u32 word = *byte++;
    word |= (u32)*byte++ << 8;
    word |= (u32)*byte++ << 16;
    word |= (u32)*byte++ << 24;
    *address = byte;
    return word;
}

void nrio_write_nand_sector_raw(const u8 *input, u32 sector)
{
    if ((nrio_nand_address & 0xfffc0000u) == 0) {
        return;
    }

    if (sector == 0) {
        nrio_send_nand_command(0x80);
        nrio_command_55(0);
    }

    if (nrio_bus_fault) return;
    REG_CARD_COMMAND[0] = 0xd3;
    REG_CARD_COMMAND[1] = 0;
    REG_CARD_COMMAND[7] = *input++;
    REG_ROMCTRL = 0xe1000008 | map_transfer_flags;
    nrio_fifo_write(input - 1);
}

void nrio_write_nand_spare(const u32 *input)
{
    if ((nrio_nand_address & 0xfffc0000u) == 0) {
        return;
    }

    nrio_send_nand_command(0x80);
    nrio_command_55(1);
    if (nrio_bus_fault) return;

    const void *end = input + 16;
    const u32 *cursor = input;

    REG_CARD_COMMAND[0] = 0xd1;
    REG_CARD_COMMAND[1] = 0x44;
    REG_CARD_COMMAND[6] = 0;
    do {
        u32 word = *cursor++;
        REG_CARD_COMMAND[2] = (u8)word;
        REG_CARD_COMMAND[3] = (u8)(word >> 8);
        REG_CARD_COMMAND[4] = (u8)(word >> 16);
        REG_CARD_COMMAND[5] = (u8)(word >> 24);
        REG_ROMCTRL = 0xa7000000 | map_transfer_flags;
        (void)read_reply();
        if (nrio_bus_fault) return;
    } while (__builtin_expect((u32)cursor != (u32)end, 1));

    nrio_send_nand_command(0x10);
    nrio_wait_nand();
}

/* Append spare metadata after the data. Never confirm if a transfer fault
 * already occurred or the spare stream ends early. */
void nrio_finish_nand_write(const u32 *input)
{
    if (nrio_bus_fault) return;
    if ((nrio_nand_address & 0xfffc0000u) == 0) {
        return;
    }
    REG_CARD_COMMAND[0] = 0xd1;
    const u32 *cursor = input;
    REG_CARD_COMMAND[1] = 0x44;
    REG_CARD_COMMAND[6] = 0;
    const void *end = cursor + 16;
    do {
        u32 word = *cursor++;
        REG_CARD_COMMAND[2] = (u8)word;
        REG_CARD_COMMAND[3] = (u8)(word >> 8);
        REG_CARD_COMMAND[4] = (u8)(word >> 16);
        REG_CARD_COMMAND[5] = (u8)(word >> 24);
        REG_ROMCTRL = 0xa7000000 | map_transfer_flags;
        (void)read_reply();
        if (nrio_bus_fault) return;
    } while (__builtin_expect((u32)cursor != (u32)end, 1));
    nrio_send_nand_command(0x10);
    nrio_wait_nand();
}
