#include "boot-identity.h"
#include "recovery/region-recovery.h"
#include <string.h>
#include <stdio.h>

bool nrio_gao_identity(const uint8_t sector[512], struct nrio_gao_identity *identity)
{
    static const uint8_t prefix[] = {
        0x67, 0x61, 0x6f, 0x00, 0x00, 0x0f, 0xc2, 0x20,
        0x40, 0x12, 0x00, 0x00, 0x80, 0xe8,
    };
    static const uint8_t suffix[] = {0x21, 0xf0, 0x68};
    *identity = (struct nrio_gao_identity){0};
    if (memcmp(sector, prefix, sizeof(prefix)) ||
        memcmp(sector + 0x10, suffix, sizeof(suffix))) return false;

    identity->save_pair[0] = sector[0x0e];
    identity->save_pair[1] = sector[0x0f];
    identity->trailer = sector[0x13];
    switch ((unsigned)sector[0x0e] << 8 | sector[0x0f]) {
        case 0x6000: identity->writer_selector = 1; break;
        case 0x6b20: identity->writer_selector = 2; break;
        case 0x7433: identity->writer_selector = 3; break;
    }
    return true;
}

bool nrio_safe_usb_pid(const uint8_t data[18], uint16_t *pid)
{
    static const uint8_t prefix[] = {0x12, 0x01, 0x10, 0x01, 0, 0, 0};
    static const uint8_t suffix[] = {0x00, 0x01, 0x04, 0x20, 0x48, 0x01};
    if (memcmp(data, prefix, sizeof(prefix)) ||
        (data[7] != 0x10 && data[7] != 0x40) ||
        data[8] != 0x66 || data[9] != 0x66 ||
        memcmp(data + 12, suffix, sizeof(suffix))) return false;
    *pid = (uint16_t)data[10] | (uint16_t)data[11] << 8;
    return true;
}

// Sample the first mapped chunk and the separately mapped ARM7 entry sector.
// The final 512-byte sector can have erased padding beyond the declared size.
// These fingerprints are intentionally outside the recovery allowlist.
const char *nrio_legacy_xulu_label(nrio_read_nand_sector read, void *context,
                                   uint32_t sectors, const struct nrio_boot_rom *rom)
{
    static const struct {
        uint32_t size, first_chunk, arm7;
        const char *label;
    } builds[] = {
        {0xbfe40, 0x4b611080, 0x5234b413, "XuluMenu Autoboot Compact"},
        {0xc1e40, 0x48bd4f18, 0x5234b413, "XuluMenu Autoboot Test"},
        {0x79440, 0xdfb8a4b4, 0x17e69339, "XuluMenu Compact Test"},
        {0xbf840, 0x671c86e5, 0x17e69339, "XuluMenu Updater Fix"},
        {0xbee40, 0x0b740a29, 0x5234b413, "XuluMenu Integrated"},
        {0xbfa40, 0x7423066b, 0x5234b413, "XuluMenu Fast"},
        {0xbf640, 0x1adcbfb9, 0x5234b413, "XuluMenu Regular"},
        {0xbf640, 0xabc60720, 0x5234b413, "XuluMenu Recheck"},
        {0xbf240, 0x99024e32, 0x5234b413, "XuluMenu Bounded"},
        {0xbf240, 0x5bef0374, 0x5234b413, "XuluMenu City Verify"},
        {0xbf240, 0x61ff3438, 0x5234b413, "XuluMenu 4 Mbit Lab"},
    };
    if (!rom || rom->kind != NRIO_BOOT_COMPACT || !rom->address ||
        (rom->address & 0x3fff) || !rom->arm7_address) return NULL;
    uint32_t chunk = 0, arm7 = 0;
    for (unsigned i = 0; i < sizeof(builds)/sizeof(*builds); ++i) {
        if (rom->size != builds[i].size) continue;
        if (!chunk && nrio_boot_fingerprint(read, context, sectors, rom->address, 0x4000, &chunk)
                      != NRIO_BOOT_HASH_OK) return NULL;
        if (chunk != builds[i].first_chunk) continue;
        if (nrio_boot_fingerprint(read, context, sectors, rom->arm7_address, 512, &arm7)
            != NRIO_BOOT_HASH_OK || arm7 != builds[i].arm7) return NULL;
        return builds[i].label;
    }
    return NULL;
}

// Compare the six contiguous uDisk allocations with an existing raw dump.
// Keep scratch buffers off the small ARM9 stack. Check Cart is synchronous.
const char *nrio_compare_udisk_dump(nrio_read_nand_sector read, void *context,
                                    uint32_t sectors, const char *path)
{
    enum { SECTOR = 512, FIRST = 0x80000, BLOCK = 0x20000, TOTAL = 6 * BLOCK };
    static uint8_t first[SECTOR], repeat[SECTOR], saved[SECTOR];
    if (!read || !path || sectors < (FIRST + TOTAL) / SECTOR) return "Dump check unavailable";
    FILE *file = fopen(path, "rb");
    if (!file) return "No readable uDisk dump";
    const char *result = "Dump matches 6/6 blocks";
    if (fseek(file, 0, SEEK_END) || ftell(file) != TOTAL || fseek(file, 0, SEEK_SET)) {
        result = "Need 768 KiB uDisk dump";
        goto done;
    }
    if (!read(context, 0x40000 / SECTOR, first) ||
        !read(context, 0x40000 / SECTOR, repeat) || memcmp(first, repeat, SECTOR)) {
        result = "Map read failed or changed";
        goto done;
    }
    for (unsigned i = 0; i < TOTAL / 0x4000; ++i) {
        const uint8_t *p = first + 4*i;
        uint32_t address = p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
        if (address != FIRST + i*0x4000) {
            result = "Nonstandard uDisk map";
            goto done;
        }
    }
    for (unsigned i = 0; i < TOTAL / SECTOR; ++i) {
        const unsigned lba = FIRST / SECTOR + i;
        if (!read(context, lba, first) || !read(context, lba, repeat)) {
            result = "uDisk read failed";
            break;
        }
        if (memcmp(first, repeat, SECTOR)) {
            result = "uDisk reads differ";
            break;
        }
        if (fread(saved, 1, SECTOR, file) != SECTOR) {
            result = "Dump read failed";
            break;
        }
        if (memcmp(first, saved, SECTOR)) {
            result = "Dump differs from cart";
            break;
        }
    }
done:
    return fclose(file) ? "Dump close failed" : result;
}
