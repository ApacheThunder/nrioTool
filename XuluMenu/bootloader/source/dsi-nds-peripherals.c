#include "dsi-nds-peripherals.h"

#include <nds.h>
#include <nds/arm7/audio.h>
#include <nds/arm7/i2c.h>
#include <nds/arm7/serial.h>

enum {
    CODEC_SPI = SPI_ENABLE | SPI_BAUD_4MHz | SPI_DEVICE_TOUCH,
    POWER_SPI = SPI_ENABLE | SPI_BAUD_1MHz | SPI_DEVICE_POWER,
    NITRO_MIX = 8,
    REVISED_SOUND_DMA = BIT(1),
    REVISED_SOUND = BIT(2),
    SOUND_ENABLE_PIN = BIT(7)
};

static bool wait_spi(void)
{
    for (unsigned i = 0; i < 4096; ++i)
        if (!(REG_SPICNT & SPI_BUSY)) return true;
    return false;
}

static bool spi_pair(u16 control, u8 command, u8 value)
{
    if (!wait_spi()) return false;
    REG_SPICNT = control | SPI_CONTINUOUS;
    REG_SPIDATA = command;
    if (!wait_spi()) return false;
    REG_SPICNT = control;
    REG_SPIDATA = value;
    return wait_spi();
}

// BPTWL register 12h bit 0 routes power-button events to DSi software.
// DS games have no such handler. Restore hardware handling before the
// DSi registers are locked, without issuing a reset or changing volume.
static bool pm_wait(void)
{
    for (unsigned i=0; i<4096; ++i)
        if (!(REG_I2CCNT & 0x80)) return true;
    return false;
}

static bool pm_send(u8 data, u8 control)
{
    REG_I2CDATA=data;
    REG_I2CCNT=control;
    if (!pm_wait()) return false;
    // Match the PM device's inter-byte delay without using a BIOS SWI.
    for (volatile unsigned i=0; i<0x180; ++i) {}
    return (REG_I2CCNT & 0x10)!=0;
}

static void restore_power_button(void)
{
    if (!pm_wait()) return;
    for (unsigned pass=0; pass<2; ++pass) {
        if (!pm_send(I2C_PM,0xc2) || !pm_send(0x12,0xc0) ||
            !pm_send(I2C_PM|1,0xc2)) break;
        REG_I2CCNT=0xe0;
        if (!pm_wait()) return;
        u8 mode=REG_I2CDATA;
        for (volatile unsigned i=0; i<0x180; ++i) {}
        REG_I2CCNT=0xc5;
        if (!pm_wait() || mode==0xff || !(mode & 1)) return;
        if (!pm_send(I2C_PM,0xc2) || !pm_send(0x12,0xc0) ||
            !pm_send(mode & ~1u,0xc0)) break;
        REG_I2CCNT=0xc5;
        if (!pm_wait() || pass==1) return;
    }
    if (REG_I2CCNT & 0x80) return;
    REG_I2CCNT=0xc5;
    (void)pm_wait();
}

void prepare_dsi_nds_peripherals(void)
{
    restore_power_button();
    // Legacy games expect the NTR sound engine and DMA behavior. Select
    // just those two compatibility bits when SCFG_EXT7 is writable.
    REG_SOUNDCNT = 0;
    const u32 scfg = REG_SCFG_EXT;
    if ((scfg & BIT(31)) && (scfg & (REVISED_SOUND_DMA | REVISED_SOUND)))
        REG_SCFG_EXT = scfg & ~(REVISED_SOUND_DMA | REVISED_SOUND);

    // Route the legacy mixer at the DS sample rate.
    REG_SNDEXTCNT = 0;
    REG_SNDEXTCNT = SNDEXTCNT_ENABLE | SNDEXTCNT_FREQ_32KHZ | SNDEXTCNT_RATIO(NITRO_MIX);

    // Unlaunch can leave the DSi audio output disabled. Enable its
    // codec output pin and initialize the speaker and headphone paths
    // before the DS touchscreen/sound transition.
    volatile u8 *const gpio_data = (volatile u8 *)0x04004c00;
    volatile u8 *const gpio_direction = (volatile u8 *)0x04004c01;
    *gpio_data |= SOUND_ENABLE_PIN;
    *gpio_direction |= SOUND_ENABLE_PIN;

    // Codec routing and the DS transition use the firmware settings
    // documented in GBATEK. Register zero selects the codec page.
    static const u8 commands[][2] = {
        {0x00, 0x00},
        {0x3f, 0xd4}, {0x40, 0x00}, {0x3a, 0x60},
        {0x00, 0x01},
        {0x23, 0x44}, {0x1f, 0xd4}, {0x20, 0xd4},
        {0x24, 0x9e}, {0x25, 0x9e}, {0x28, 0x4e}, {0x29, 0x4e},
        {0x2a, 0x14}, {0x2b, 0x14},
        {0x26, 0xa7}, {0x27, 0xa7}, {0x2e, 0x03},
        {0x00, 0x03}, {0x03, 0x00},
        {0x00, 0x01}, {0x21, 0x20}, {0x22, 0xf0}, {0x22, 0x70},
        {0x00, 0x00}, {0x52, 0x80}, {0x51, 0x00},
        {0x00, 0x03},
    };
    for (unsigned i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i)
        if (!spi_pair(CODEC_SPI, commands[i][0] << 1, commands[i][1])) goto done;

    if (!spi_pair(CODEC_SPI, (0x02 << 1) | 1, 0)) goto done;
    const u8 adc = REG_SPIDATA;
    if (!spi_pair(CODEC_SPI, 0x02 << 1, adc | 0x80) ||
        !spi_pair(CODEC_SPI, 0x00, 0xff) ||
        !spi_pair(CODEC_SPI, 0x05 << 1, 0x00)) goto done;

    if (spi_pair(POWER_SPI, PM_READ_REGISTER | PM_CONTROL_REG, 0)) {
        const u8 power = REG_SPIDATA;
        if (power != 0xff)
            (void)spi_pair(POWER_SPI, PM_CONTROL_REG,
                           (power | PM_SOUND_AMP) & ~(PM_SOUND_MUTE | PM_SYSTEM_PWR));
    }
done:
    REG_SPICNT = 0;
    REG_SOUNDCNT = SOUND_ENABLE | 127;
}
