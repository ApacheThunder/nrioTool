#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "udisk/menu/udisk-upgrade-check.h"
#include "dump-cart/srl-dump.h"
#include "recovery/archive-safe-mode.h"
#include "diagnostics/boot-identity.h"
#include "recovery/region-recovery.h"

enum { SECTOR = 512, NAND_BYTES = 0x300000, FIRST = 0x80000 };
static uint8_t nand[NAND_BYTES];
static uint32_t addresses[NRIO_SRL_MAP_ENTRIES];

uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *data, size_t size)
{
    while (size--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return crc;
}

bool nrio_recovery_read(uint32_t lba, uint32_t count, void *data)
{
    if (lba >= NAND_BYTES / SECTOR || count > NAND_BYTES / SECTOR - lba) return false;
    memcpy(data, nand + lba * SECTOR, count * SECTOR);
    return true;
}

static bool read_sector(void *context, uint32_t lba, uint8_t data[SECTOR])
{
    (void)context;
    return nrio_recovery_read(lba, 1, data);
}

static void le32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (i * 8));
}

static int check_safe_mode(const char *path, const char *label, uint32_t expected)
{
    FILE *file = fopen(path, "rb");
    assert(file);
    memset(nand, 0xff, sizeof(nand));
    size_t total = 0;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned address = 0x20000 + (7 - i) * NRIO_SRL_MAP_BLOCK;
        le32(nand + 0x8000 + 4 * i, address);
        total += fread(nand + address, 1, NRIO_SRL_MAP_BLOCK, file);
    }
    assert(total >= 0x13400 && !ferror(file) && fclose(file) == 0);
    const struct nrio_boot_rom rom = nrio_inspect_boot(0x8000, NAND_BYTES / SECTOR);
    struct nrio_safe_mode_identity identity;
    assert(nrio_safe_mode_identity(NAND_BYTES / SECTOR, &rom, &identity));
    assert(identity.arm9_crc == expected);
    if (expected == 0xdca3e6fc && rom.size == 0) assert(rom.kind == NRIO_BOOT_UNKNOWN);
    if (expected == 0xc31cb9f8) assert(rom.kind == NRIO_BOOT_COMPACT);
    const char *match = nrio_archive_safe_mode(identity.arm9_crc);
    assert(match && !strcmp(match, label));
    assert(nrio_archive_safe_mode(identity.arm9_crc ^ 1) == NULL);
    const unsigned copies = expected == 0xdca3e6fc ? 1u : 2u;
    assert(identity.usb_descriptors == copies && identity.usb_pid == 0x5679);
    assert(!identity.usb_pid_mismatch);

    /* Add a distinct PID split across an ARM9 sector boundary. */
    static const uint8_t descriptor[] = {
        0x12, 0x01, 0x10, 0x01, 0, 0, 0, 0x10, 0x66, 0x66, 0x78, 0x56,
        0x00, 0x01, 0x04, 0x20, 0x48, 0x01,
    };
    uint8_t *crossing = nand + rom.address + 0x3fa;
    uint8_t original[sizeof(descriptor)];
    memcpy(original, crossing, sizeof(original));
    memcpy(crossing, descriptor, sizeof(descriptor));
    assert(nrio_safe_mode_identity(NAND_BYTES / SECTOR, &rom, &identity));
    assert(identity.usb_descriptors == copies + 1 && identity.usb_pid == 0x5678);
    assert(identity.usb_pid_mismatch && identity.other_pid == 0x5679);
    memcpy(crossing, original, sizeof(original));

    /* Reject a different header even when given an otherwise valid ROM plan. */
    nand[rom.address + 0x80] ^= 1;
    assert(!nrio_safe_mode_identity(NAND_BYTES / SECTOR, &rom, &identity));
    nand[rom.address + 0x80] ^= 1;

    /* The diagnostic must refuse an ARM9 mapping outside safe mode. */
    le32(nand + 0x8004, 0x40000);
    assert(!nrio_safe_mode_identity(NAND_BYTES / SECTOR, &rom, &identity));
    printf("%s safe-mode ARM9 matched (%08X).\n", label, expected);
    return 0;
}

static int check_identity(void)
{
    uint8_t prefix[512] = {
        0x67, 0x61, 0x6f, 0, 0, 0x0f, 0xc2, 0x20, 0x40, 0x12, 0, 0, 0x80, 0xe8,
        0x60, 0, 0x21, 0xf0, 0x68, 0xcf,
    };
    struct nrio_gao_identity gao;
    assert(nrio_gao_identity(prefix, &gao) && gao.writer_selector == 1 && gao.trailer == 0xcf);
    prefix[0x0e] = 0x6b;
    prefix[0x0f] = 0x20;
    prefix[0x13] = 0x4f;
    assert(nrio_gao_identity(prefix, &gao) && gao.writer_selector == 2 && gao.trailer == 0x4f);
    prefix[0x0e] = 0x74;
    prefix[0x0f] = 0x33;
    assert(nrio_gao_identity(prefix, &gao) && gao.writer_selector == 3);
    prefix[0x0e] ^= 1;
    assert(nrio_gao_identity(prefix, &gao) && gao.writer_selector == 0);
    prefix[0x12] ^= 1;
    assert(!nrio_gao_identity(prefix, &gao));

    /* Do not label a real DS-style direct ROM above 0x80000 as uDisk. */
    memset(nand, 0xff, sizeof(nand));
    const uint32_t target = 0x90000, table = 0x8000, sectors = NAND_BYTES / SECTOR;
    le32(nand + table, target);
    uint8_t *header = nand + target;
    memset(header, 0, 512);
    memcpy(header + 0x0c, "ABCD", 4);
    le32(header + 0x20, 0x400);
    le32(header + 0x2c, 0x100);
    le32(header + 0x30, 0x600);
    le32(header + 0x3c, 0x80);
    le32(header + 0x80, 0x800);
    uint16_t crc = nrio_safe_mode_crc16(header, 0x15e);
    header[0x15e] = crc;
    header[0x15f] = crc >> 8;
    assert(nrio_srl_direct_ds(target, sectors) == 0x800);
    assert(!nrio_srl_direct_ds(target, target / SECTOR));
    struct nrio_srl_layout layout = nrio_srl_detect(sectors);
    assert(layout.stage2_table == table && layout.bootleg && !layout.udisk_table);
    uint32_t blocks;
    assert(nrio_srl_plan(table, sectors, addresses, &blocks) && blocks == 1 && addresses[0] == target);
    le32(header + 0x80, 0xc000);
    le32(nand + table + 4, target + 0x8000);
    le32(nand + table + 8, target + 0x4000);
    assert(nrio_srl_plan(table, sectors, addresses, &blocks) && blocks == 3);
    assert(addresses[1] == target + 0x8000 && addresses[2] == target + 0x4000);
    le32(nand + table + 8, target);
    assert(!nrio_srl_plan(table, sectors, addresses, &blocks));
    le32(nand + table + 8, NAND_BYTES);
    assert(!nrio_srl_plan(table, sectors, addresses, &blocks));
    le32(header + 0x80, 0x800);
    memset(nand + table + 4, 0xff, 8);
    puts("PASS reordered dump chunks, duplicate and out-of-range rejection");
    header[0x15e] ^= 1;
    assert(!nrio_srl_direct_ds(target, sectors));
    memcpy(header + 0x0c, "DSGB", 4);
    crc = nrio_safe_mode_crc16(header, 0x15e);
    header[0x15e] = crc;
    header[0x15f] = crc >> 8;
    assert(!nrio_srl_direct_ds(target, sectors));
    layout = nrio_srl_detect(sectors);
    assert(layout.udisk_table == table && !layout.stage2_table);
    puts("GAO identity and direct-boot routing checks passed.");
    return 0;
}

static bool unstable_read(void *ctx, uint32_t lba, uint8_t data[SECTOR])
{
    unsigned *reads = ctx;
    if (!read_sector(NULL, lba, data)) return false;
    if (++*reads == 2) data[0] ^= 1;
    return true;
}

static int check_legacy(const char *path, const char *expected)
{
    const uint32_t sectors = NAND_BYTES / SECTOR;
    for (unsigned fragmented = 0; fragmented < 2; ++fragmented) {
        uint32_t table = fragmented ? 0x8000 : 0x40000;
        memset(nand, 0xff, sizeof(nand));
        FILE *f = fopen(path, "rb");
        assert(f);
        for (unsigned i = 0; i < 64; ++i) {
            uint32_t addr = FIRST + i * (fragmented+1) * NRIO_SRL_MAP_BLOCK;
            if (!fread(nand+addr, 1, NRIO_SRL_MAP_BLOCK, f)) break;
            le32(nand + table + i*4, addr);
        }
        assert(!ferror(f) && !fclose(f));
        struct nrio_boot_rom rom = nrio_inspect_boot(table, sectors);
        const char *name = nrio_legacy_xulu_label(read_sector, NULL, sectors, &rom);
        if (!strcmp(expected, "unknown")) {
            assert(!name);
            continue;
        }
        assert(rom.kind == NRIO_BOOT_COMPACT && name && !strcmp(name, expected));
        assert(nrio_udisk_classify(read_sector, NULL, sectors) == NRIO_UDISK_LAYOUT_UNKNOWN);
        assert(!nrio_identify_archived_udisk(read_sector, NULL, sectors, table));
        unsigned reads = 0;
        assert(!nrio_legacy_xulu_label(unstable_read, &reads, sectors, &rom));
        assert(!nrio_legacy_xulu_label(read_sector, NULL, rom.arm7_address/SECTOR, &rom));
        nand[rom.arm7_address] ^= 1;
        assert(!nrio_legacy_xulu_label(read_sector, NULL, sectors, &rom));
        nand[rom.arm7_address] ^= 1;
        nand[rom.address+0x1000] ^= 1;
        assert(!nrio_legacy_xulu_label(read_sector, NULL, sectors, &rom));
        nand[rom.address+0x1000] ^= 1;
        rom.kind = NRIO_BOOT_UNKNOWN;
        assert(!nrio_legacy_xulu_label(read_sector, NULL, sectors, &rom));
    }
    printf("PASS both boot maps: %s\n", expected);
    return 0;
}

static bool dump_read(void *context, uint32_t lba, uint8_t *data)
{
    unsigned *reads = context;
    if (++*reads == 6) return false;
    return read_sector(NULL, lba, data);
}

static int check_dump(const char *path)
{
    const unsigned sectors = NAND_BYTES / SECTOR, bytes = 0xc0000;
    memset(nand, 0xff, sizeof nand);
    for (unsigned i = 0; i < 48; i++)
        le32(nand + 0x40000 + 4*i, FIRST + 0x4000*i);
    for (unsigned i = 0; i < bytes; ++i) nand[FIRST+i] = (uint8_t)(i ^ (i >> 11));
    for (unsigned size = bytes - 1; size <= bytes + 1; ++size) {
        FILE *f = fopen(path, "wbx");
        assert(f && fwrite(nand + FIRST, 1, size, f) == size && !fclose(f));
        const char *result = nrio_compare_udisk_dump(read_sector, NULL, sectors, path);
        if (size != bytes) {
            assert(!strcmp(result, "Need 768 KiB uDisk dump") && !remove(path));
            continue;
        }
        assert(!strcmp(result, "Dump matches 6/6 blocks"));
        for (unsigned i = 1; i <= 6; ++i) {
            nand[FIRST + i*0x20000 - 1] ^= 1;
            assert(!strcmp(nrio_compare_udisk_dump(read_sector, NULL, sectors, path),
                           "Dump differs from cart"));
            nand[FIRST + i*0x20000 - 1] ^= 1;
        }
        unsigned reads = 0;
        assert(!strcmp(nrio_compare_udisk_dump(dump_read, &reads, sectors, path), "uDisk read failed"));
        reads = 0;
        assert(!strcmp(nrio_compare_udisk_dump(unstable_read, &reads, sectors, path),
                       "Map read failed or changed"));
        nand[0x40000 + 47*4] ^= 1;
        assert(!strcmp(nrio_compare_udisk_dump(read_sector, NULL, sectors, path),
                       "Nonstandard uDisk map"));
        assert(!remove(path));
    }
    puts("PASS full uDisk comparison, six mismatches, wrong lengths, map and read errors");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "dump")) return check_dump(argv[2]);
    if (argc == 2 && !strcmp(argv[1], "identity")) return check_identity();
    if (argc == 4 && !strcmp(argv[1], "legacy")) return check_legacy(argv[2], argv[3]);
    assert(argc == 5);
    if (!strcmp(argv[1], "safe"))
        return check_safe_mode(argv[2], argv[3], (uint32_t)strtoul(argv[4], NULL, 16));
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    char *label = argv[2];
    unsigned bytes = (unsigned)strtoul(argv[3], NULL, 16), blocks;
    const uint32_t map = (uint32_t)strtoul(argv[4], NULL, 16);
    size_t total = 0;
    memset(nand, 0xff, sizeof(nand));
    for (unsigned i = 0; i < 72; ++i) {
        unsigned offset = FIRST + i * 2 * NRIO_SRL_MAP_BLOCK;
        le32(nand + map + i * 4, offset);
        total += fread(nand + offset, 1, NRIO_SRL_MAP_BLOCK, file);
    }
    assert(total >= bytes && !ferror(file) && fclose(file) == 0);
    const struct nrio_udisk_archive *archive = nrio_identify_archived_udisk(
        read_sector, NULL, NAND_BYTES / SECTOR, map);
    assert(archive && !strcmp(archive->name, label) && archive->bytes == bytes);
    for (unsigned i = 0; i < sizeof(archive->image_crc) / sizeof(archive->image_crc[0]); ++i)
        assert(archive->image_crc[i] == 0);
    assert(nrio_srl_plan(map, NAND_BYTES / SECTOR, addresses, &blocks));
    assert(blocks == (bytes + NRIO_SRL_MAP_BLOCK - 1) / NRIO_SRL_MAP_BLOCK);
    if (archive->wrapped) {
        unsigned last = blocks - 1;
        le32(nand + map + last * 4, UINT32_MAX);
        assert(!nrio_srl_plan(map, NAND_BYTES / SECTOR, addresses, &blocks));
        le32(nand + map + last * 4, FIRST + last * 2 * NRIO_SRL_MAP_BLOCK);
    }

    /* The second sampled sector is mapped non-contiguously. A corrupt
       sector or an out-of-range entry must not reproduce the match. */
    nand[FIRST + 4 * NRIO_SRL_MAP_BLOCK] ^= 1;
    assert(!nrio_identify_archived_udisk(read_sector, NULL, NAND_BYTES / SECTOR, map));
    nand[FIRST + 4 * NRIO_SRL_MAP_BLOCK] ^= 1;
    le32(nand + map + 8, NAND_BYTES);
    assert(!nrio_identify_archived_udisk(read_sector, NULL, NAND_BYTES / SECTOR, map));
    le32(nand + map + 8, FIRST + 4 * NRIO_SRL_MAP_BLOCK);
    memcpy(nand + map - 4, "QAFE", 4);
    assert(!nrio_identify_archived_udisk(read_sector, NULL, NAND_BYTES / SECTOR, map));

    /* Read-only archive recognition must not loosen the upgrade gate. */
    assert(nrio_udisk_classify(read_sector, NULL, NAND_BYTES / SECTOR) == NRIO_UDISK_LAYOUT_UNKNOWN);
    printf("%s passed on map 0x%X.\n", label, map);
}
