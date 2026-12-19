#include "launch-spinner.h"
#include "save-transport.h"

#include <string.h>

#ifdef XULU_STANDALONE_TWL
#include <nds.h>
#include <nds/card.h>

static bool eeprom_ready(void)
{
    const u16 saved = REG_AUXSPICNT;
    const u16 spi = CARD_ENABLE | CARD_SPI_ENABLE;
    vu16 *const data = (vu16 *)0x040001a2;
    REG_AUXSPICNT = spi | CARD_SPI_HOLD;
    *data = SPI_EEPROM_RDSR;
    unsigned budget = 4096;
    while ((REG_AUXSPICNT & CARD_SPI_BUSY) && --budget);
    if (budget) {
        REG_AUXSPICNT = spi;
        *data = 0;
        budget = 4096;
        while ((REG_AUXSPICNT & CARD_SPI_BUSY) && --budget);
    }
    const bool ready = budget && !(*data & 1);
    REG_AUXSPICNT = saved;
    return ready;
}

#endif

static void set_address(uint8_t frame[8], uint32_t address)
{
    for (unsigned i = 0; i < 4; ++i) frame[i + 1] = address >> (24 - i * 8);
}

static bool set_window(const struct xulu_sram_bus *bus, uint32_t word)
{
    uint8_t frame[8] = {0xc1};
    uint32_t reply;
    set_address(frame, word);
    return bus->transfer(bus->context, XULU_SRAM_REPLY, frame, 0xaf000000, &reply, 1);
}

bool xulu_sram_select_standard_eeprom(const struct xulu_sram_bus *bus)
{
    // Stock uDisk sends this pair before starting XMenu. Native XuluMenu
    // does not go through uDisk, so set it before using the menu SRAM window.
    return bus && bus->transfer &&
           set_window(bus, 0x0b6b0000) && set_window(bus, 0x0c200000);
}

static bool read_window(const struct xulu_sram_bus *bus, uint32_t offset, uint32_t fifo[128])
{
    uint8_t frame[8] = {0};
    set_address(frame, 0x08000000 + offset * 2);
    return bus->transfer(bus->context, XULU_SRAM_READ, frame, 0xa9180000, fifo, 128);
}

bool xulu_sram_read(const struct xulu_sram_bus *bus, uint8_t *data)
{
    if (!bus || !bus->transfer || !data) return false;
    bool ok = set_window(bus, 0x0d000000);
    for (uint32_t i = 0; ok && i < XULU_STOCK_SRAM_BYTES; i += 256) {
        uint32_t fifo[128];
        ok = read_window(bus, i, fifo);
        if (ok) for (unsigned j = 0; j < 128; ++j) {
            data[i + j * 2] = fifo[j];
            data[i + j * 2 + 1] = fifo[j] >> 16;
        }
        if (ok) XULU_PROGRESS();
    }
    // Attempt to restore normal addressing even after a short transfer.
    if (!set_window(bus, 0x0d210000) || !ok) return false;
#ifdef XULU_STANDALONE_TWL
    // A disconnected save interface can return a complete erased image.
    for (unsigned i = 0; i < XULU_STOCK_SRAM_BYTES; ++i)
        if (data[i] != 0xff) return true;
#ifdef XULU_MENU
    if (!isDSiMode()) return true;
#endif
    return eeprom_ready();
#else
    return true;
#endif
}

static bool upload(const struct xulu_sram_bus *bus, const uint8_t *data, const uint8_t *current,
                   struct xulu_sram_sample *sample)
{
    if (!bus || !bus->transfer || !data) return false;
    if (sample) sample->valid = false;
    bool ok = set_window(bus, 0x0d000000);
    for (uint32_t i = 0; ok && i < XULU_STOCK_SRAM_BYTES; i += 128) {
        if (current && !memcmp(data + i, current + i, 128)) continue;
        uint8_t first[8] = {0x87};
        uint8_t rest[8] = {0x7e, 0, 0, 0, 0x7e};
        uint32_t reply, fifo[128] = {0};
        set_address(first, 0x08000000 + i * 2);
        first[6] = data[i];
        rest[2] = data[i + 1];
        rest[6] = data[i + 2];
        for (unsigned j = 3; j < 128; ++j)
            fifo[j - 3] = (uint32_t)data[i + j] << 16 | 0x7e;
        if (bus->write_stripe) {
            ok = bus->write_stripe(bus->context, first, rest, fifo);
        } else {
            ok = bus->transfer(bus->context, XULU_SRAM_REPLY, first, 0xaf000000, &reply, 1) &&
                 bus->transfer(bus->context, XULU_SRAM_WRITE, rest, 0xe9000000, fifo, 128);
        }
        if (ok) XULU_PROGRESS();
    }
    // Diagnostic only. Sample the first previously mismatched byte while
    // the window is still open, then leave the ordinary readback intact.
    // Do this after the complete retry, never between 87/7E write commands.
    if (ok && current && sample) {
        uint32_t index = 0;
        while (index < XULU_STOCK_SRAM_BYTES && data[index] == current[index]) ++index;
        if (index < XULU_STOCK_SRAM_BYTES) {
            uint32_t fifo[128];
            if (read_window(bus, index & ~255u, fifo)) {
                const uint32_t word = fifo[(index & 255u) / 2];
                *sample = (struct xulu_sram_sample){ index, word, data[index],
                                                    (uint8_t)(word >> ((index & 1u) * 16)), true };
            } else {
                ok = false;
            }
        }
    }
    return set_window(bus, 0x0d210000) && ok;
}

bool xulu_sram_write(const struct xulu_sram_bus *bus, const uint8_t *data)
{
    return upload(bus, data, NULL, NULL);
}

bool xulu_sram_retry_changed(const struct xulu_sram_bus *bus, const uint8_t *data,
                             const uint8_t *current, struct xulu_sram_sample *sample)
{
    return current && upload(bus, data, current, sample);
}
