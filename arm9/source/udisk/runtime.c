#include "runtime.h"

static uint32_t read_le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

/* Installed runtime ARM9 0x0200388C. Dispatch is separated from endpoint
   control and command side effects. */
enum udisk_usb_command udisk_usb_decode_wrapper(const uint8_t *packet, size_t length,
                                                struct udisk_usb_wrapper *wrapper)
{
    if (length != 31 || read_le32(packet) != UINT32_C(0x43425355))
        return UDISK_USB_BAD_WRAPPER;

    wrapper->tag = read_le32(packet + 4);
    wrapper->transfer_bytes = read_le32(packet + 8);
    wrapper->flags = packet[12];
    if (packet[13] != 0 || packet[14] == 0 || packet[14] > 16)
        return UDISK_USB_UNSUPPORTED;

    switch (packet[15]) {
    case 0x00: return UDISK_USB_TEST_UNIT_READY;
    case 0x03: return UDISK_USB_REQUEST_SENSE;
    case 0x12: return UDISK_USB_INQUIRY;
    case 0x1a: return UDISK_USB_MODE_SENSE_6;
    case 0x23: return UDISK_USB_READ_FORMAT_CAPACITIES;
    case 0x25: return UDISK_USB_READ_CAPACITY;
    case 0x28: return UDISK_USB_READ_10;
    case 0x2a: return UDISK_USB_WRITE_10;
    case 0x2f: return UDISK_USB_VERIFY_10;
    case 0x5a: return UDISK_USB_MODE_SENSE_10;
    default: return UDISK_USB_UNSUPPORTED;
    }
}

/* ARM9 0x020037C4. The original uses only the low 24 bits of the CDB LBA. */
bool udisk_usb_rw10_range(const uint8_t packet[31], uint32_t *byte_offset, uint32_t *byte_count)
{
    uint32_t lba = ((uint32_t)packet[18] << 16) | ((uint32_t)packet[19] << 8) | packet[20];
    uint32_t sectors = ((uint32_t)packet[22] << 8) | packet[23];
    *byte_offset = lba * 512;
    *byte_count = sectors * 512;
    return *byte_count == read_le32(packet + 8);
}

static void write_le(uint8_t *dest, uint32_t value, size_t length)
{
    for (size_t byte = 0; byte < length; ++byte)
        dest[byte] = (uint8_t)(value >> (byte * 8));
}

/* The boot sector assembled by ARM9 0x02000E54. The NAND operations and
   subsequent reads of the new filesystem are outside this function. */
bool udisk_build_volume_boot_sector(uint32_t sectors, uint8_t boot_sector[512])
{
    if (sectors < 0x100 || sectors > 0x7fffff)
        return false;

    uint32_t entries = ((sectors - 0x100) >> 7) + 2;
    bool fat16 = entries > 0xff7;
    uint32_t bytes = fat16 ? entries * 2 : (entries * 3 + 1) / 2;
    entries -= (bytes + 511) / 512;
    bytes = fat16 ? entries * 2 : (entries * 3 + 1) / 2;
    uint32_t fat_sectors = (bytes + 511) / 512;
    uint32_t reserved = 0x80 - (fat_sectors * 2 & 0x7f);

    for (size_t byte = 0; byte < 512; ++byte)
        boot_sector[byte] = 0;
    boot_sector[0] = 0xeb;
    boot_sector[1] = 0x3c;
    boot_sector[2] = 0x90;
    const char oem[] = "DSGBAFLS";
    const char label[] = "FLASHFORMAT";
    const char format[] = "FAT1?   ";
    for (size_t byte = 0; byte < sizeof(oem) - 1; ++byte)
        boot_sector[3 + byte] = (uint8_t)oem[byte];
    write_le(boot_sector + 11, 512, 2);
    boot_sector[13] = 0x80;
    write_le(boot_sector + 14, reserved, 2);
    boot_sector[16] = 2;
    write_le(boot_sector + 17, 2048, 2);
    if (sectors * 512 > 0x2000000)
        write_le(boot_sector + 32, sectors, 4);
    else
        write_le(boot_sector + 19, sectors, 2);
    boot_sector[21] = 0xf8;
    write_le(boot_sector + 22, fat_sectors, 2);
    boot_sector[24] = 0x20;
    boot_sector[26] = 2;
    boot_sector[38] = 0x29;
    boot_sector[39] = 0x91;
    for (size_t byte = 0; byte < sizeof(label) - 1; ++byte)
        boot_sector[43 + byte] = (uint8_t)label[byte];
    for (size_t byte = 0; byte < sizeof(format) - 1; ++byte)
        boot_sector[54 + byte] = (uint8_t)format[byte];
    boot_sector[58] = fat16 ? '6' : '2';
    boot_sector[510] = 0x55;
    boot_sector[511] = 0xaa;
    return true;
}

bool udisk_format_volume(const struct udisk_format_io *io, uint32_t sectors,
                         uint8_t workspace[UDISK_FORMAT_WORKSPACE_BYTES])
{
    uint8_t boot_sector[512];
    if (!io || !io->write_sectors || !workspace ||
        !udisk_build_volume_boot_sector(sectors, boot_sector))
        return false;

    enum { CHUNK_SECTORS = UDISK_FORMAT_WORKSPACE_BYTES / 512 };
    uint32_t reserved = boot_sector[14] | (uint32_t)boot_sector[15] << 8;
    uint32_t fat_sectors = boot_sector[22] | (uint32_t)boot_sector[23] << 8;
    uint32_t root = reserved + 2 * fat_sectors;
    if (root > sectors || CHUNK_SECTORS > sectors - root)
        return false;

    /* Stock writes both FATs in 64 KiB chunks, followed by the root
       directory and boot sector. The first chunk seeds the reserved entries. */
    for (size_t i = 0; i < UDISK_FORMAT_WORKSPACE_BYTES; ++i) workspace[i] = 0;
    for (unsigned copy = 0; copy < 2; ++copy) {
        uint32_t start = reserved + copy * fat_sectors;
        workspace[0] = boot_sector[21];
        workspace[1] = 0xff;
        workspace[2] = 0xff;
        workspace[3] = boot_sector[58] == '6' ? 0xff : 0;
        for (uint32_t offset = 0; offset <= fat_sectors; offset += CHUNK_SECTORS) {
            if (!io->write_sectors(io->context, start + offset, CHUNK_SECTORS, workspace))
                return false;
            workspace[0] = workspace[1] = workspace[2] = workspace[3] = 0;
        }
    }
    // Match the BPB label in the first root entry as in the 32 KiB layout.
    for (size_t i = 0; i < 11; ++i) workspace[i] = boot_sector[43 + i];
    workspace[11] = 0x08;
    return io->write_sectors(io->context, root, CHUNK_SECTORS, workspace) &&
           io->write_sectors(io->context, 0, 1, boot_sector);
}

// Two FATs, a reserved area with backup boot records, and cluster 2 as
// the root. Round each table to 16 sectors so the data area is B7 aligned.
bool udisk_build_fat32_boot(uint32_t sectors, uint8_t boot[512], uint32_t *first)
{
    if (!boot || !first || sectors < 0x200000 || sectors > 0x400000) return false;
    uint32_t span = ((sectors / 32 + 2 + 127) / 128 + 15) & ~15u;
    uint32_t data = 32 + 2 * span;
    if ((sectors - data) / 32 < 65525) return false;
    for (unsigned i = 0; i < 512; ++i) boot[i] = 0;
    boot[0] = 0xeb; boot[1] = 0x58; boot[2] = 0x90;
    for (unsigned i = 0; i < 8; ++i) {
        boot[3+i] = "DSGBAFLS"[i];
        boot[82+i] = "FAT32   "[i];
    }
    write_le(boot+11, 512, 2);
    boot[13] = 32; boot[14] = 32; boot[16] = 2;
    boot[21] = 0xf8; boot[24] = 32; boot[26] = 2;
    write_le(boot+32, sectors, 4);
    write_le(boot+36, span, 4);
    boot[44] = 2; boot[48] = 1; boot[50] = 6;
    boot[64] = 0x80; boot[66] = 0x29; boot[67] = 0x91;
    for (unsigned i = 0; i < 11; ++i) boot[71+i] = "FLASHFORMAT"[i];
    boot[510] = 0x55; boot[511] = 0xaa;
    *first = data;
    return true;
}

// Generate one sector at a time so the DS never needs a 1 MiB FAT buffer.
void udisk_fat32_sector(const uint8_t boot[512], uint32_t first, uint32_t lba, uint8_t out[512])
{
    if (lba == 0 || lba == 6) {
        for (unsigned i = 0; i < 512; ++i) out[i] = boot[i];
        return;
    }
    for (unsigned i = 0; i < 512; ++i) out[i] = 0;
    if (lba == 1 || lba == 7) {
        write_le(out, 0x41615252, 4);
        write_le(out+484, 0x61417272, 4);
        uint32_t sectors = (uint32_t)boot[32] | ((uint32_t)boot[33]<<8) |
                           ((uint32_t)boot[34]<<16) | ((uint32_t)boot[35]<<24);
        write_le(out+488, (sectors-first)/32-1, 4); // Cluster 2 holds the root.
        write_le(out+492, 3, 4);
    }
    if (lba == 1 || lba == 2 || lba == 7 || lba == 8) {
        out[510] = 0x55; out[511] = 0xaa;
    } else if (lba == 32 || lba == 32+(first-32)/2) {
        write_le(out, 0x0ffffff8, 4);
        write_le(out+4, 0x0fffffff, 4);
        write_le(out+8, 0x0fffffff, 4);
    } else if (lba == first) {
        for (unsigned i = 0; i < 11; ++i) out[i] = boot[71+i];
        out[11] = 8;
    }
}

static unsigned aligned_bits(unsigned spc, uint32_t sectors, uint32_t data_lba)
{
    if (data_lba >= sectors) return 0;
    const uint32_t clusters = (sectors - data_lba) / spc;
    if (!clusters || clusters >= 65525) return 0;
    return clusters < 4085 ? 12 : 16;
}

/* Size the FAT from the actual cluster count, not the text label.
   Pad the reserved region so even cluster 2 starts on a B7 boundary. */
bool udisk_build_aligned_boot_sector(unsigned spc, uint32_t sectors, uint8_t boot[512],
                                        uint32_t *data_lba)
{
    enum { ALIGN = 32, ROOT_SECTORS = 32, MIN_RESERVED = 8 };
    if ((spc != 32 && spc != 64) || !boot || !data_lba || sectors > 0x400000) return false;
    if (spc == 32 && sectors >= 0x200000 && udisk_build_fat32_boot(sectors, boot, data_lba))
        return true;
    for (uint32_t fat_sectors = 1; fat_sectors <= 256; ++fat_sectors) {
        uint32_t root_end = MIN_RESERVED + 2 * fat_sectors + ROOT_SECTORS;
        uint32_t first = (root_end + ALIGN - 1) & ~(uint32_t)(ALIGN - 1);
        if (first >= sectors) break;
        uint32_t clusters = (sectors - first) / spc;
        const unsigned bits = aligned_bits(spc, sectors, first);
        if (!bits) continue;
        bool fat16 = bits == 16;
        uint32_t entries = clusters + 2;
        uint32_t bytes = fat16 ? entries * 2 : (entries * 3 + 1) / 2;
        if (bytes > fat_sectors * 512) continue;
        if (!udisk_build_volume_boot_sector(sectors, boot)) return false;
        boot[13] = spc;
        write_le(boot + 14, first - 2 * fat_sectors - ROOT_SECTORS, 2);
        write_le(boot + 17, ROOT_SECTORS * (512 / 32), 2);
        write_le(boot + 22, fat_sectors, 2);
        boot[58] = fat16 ? '6' : '2';
        *data_lba = first;
        return true;
    }
    return false;
}

bool udisk_format_aligned(unsigned spc, const struct udisk_format_io *io, uint32_t sectors,
                             uint8_t workspace[UDISK_FORMAT_WORKSPACE_BYTES],
                             uint32_t *data_lba)
{
    enum { CHUNK_SECTORS = UDISK_FORMAT_WORKSPACE_BYTES / 512 };
    uint8_t boot[512];
    if (!io || !io->write_sectors || !workspace ||
        !udisk_build_aligned_boot_sector(spc, sectors, boot, data_lba)) return false;

    if (!boot[22] && !boot[23]) {
        for (uint32_t lba=1; lba<*data_lba+spc; ++lba) {
            udisk_fat32_sector(boot, *data_lba, lba, workspace);
            if (!io->write_sectors(io->context, lba, 1, workspace)) return false;
        }
        return io->write_sectors(io->context, 0, 1, boot);
    }
    uint32_t reserved = boot[14] | (uint32_t)boot[15] << 8;
    uint32_t fat_sectors = boot[22] | (uint32_t)boot[23] << 8;
    uint32_t root = reserved + 2 * fat_sectors;
    for (size_t i = 0; i < UDISK_FORMAT_WORKSPACE_BYTES; ++i) workspace[i] = 0;
    for (uint32_t lba = 1; lba < *data_lba;) {
        /* Stop chunks at each FAT and the root so they can be seeded. */
        uint32_t end = lba < reserved ? reserved :
                       lba < reserved + fat_sectors ? reserved + fat_sectors :
                       lba < root ? root : *data_lba;
        uint32_t count = end - lba;
        if (count > CHUNK_SECTORS) count = CHUNK_SECTORS;
        if (lba == reserved || lba == reserved + fat_sectors) {
            workspace[0] = boot[21];
            workspace[1] = workspace[2] = 0xff;
            workspace[3] = boot[58] == '6' ? 0xff : 0;
        } else if (lba == root) {
            for (size_t i = 0; i < 11; ++i) workspace[i] = boot[43 + i];
            workspace[11] = 0x08;
        }
        if (!io->write_sectors(io->context, lba, count, workspace)) return false;
        for (size_t i = 0; i < 12; ++i) workspace[i] = 0;
        lba += count;
    }
    return io->write_sectors(io->context, 0, 1, boot);
}

unsigned udisk_aligned_32k_fat_bits(uint32_t sectors, uint32_t data_lba)
{
    return aligned_bits(64, sectors, data_lba);
}

bool udisk_build_aligned_32k_boot_sector(uint32_t sectors, uint8_t boot[512],
                                        uint32_t *data_lba)
{
    return udisk_build_aligned_boot_sector(64, sectors, boot, data_lba);
}

bool udisk_format_aligned_32k(const struct udisk_format_io *io, uint32_t sectors,
                             uint8_t workspace[UDISK_FORMAT_WORKSPACE_BYTES],
                             uint32_t *data_lba)
{
    return udisk_format_aligned(64, io, sectors, workspace, data_lba);
}

bool udisk_ftl_metadata_ranges(uint32_t data_base, uint32_t erase_bytes,
                               struct udisk_ftl_metadata *metadata)
{
    const uint32_t region = 0x100000;
    if (!metadata || (erase_bytes != 0x20000 && erase_bytes != 0x40000) ||
        data_base < 2 * region || data_base % erase_bytes)
        return false;
    *metadata = (struct udisk_ftl_metadata){
        data_base - 2 * region, data_base - region, data_base
    };
    return true;
}

static void store_physical_entry(uint8_t *entry, uint32_t address)
{
    entry[0] = (uint8_t)(address >> 24);
    entry[1] = (uint8_t)(address >> 16);
}

bool udisk_encode_physical_table(uint32_t data_base, uint32_t erase_bytes,
                                 const uint16_t *blocks, size_t count,
                                 uint8_t table[UDISK_FTL_TABLE_BYTES])
{
    struct udisk_ftl_metadata metadata;
    const size_t entries = UDISK_FTL_TABLE_BYTES / 2;
    if (!table || count > entries || (count && !blocks) ||
        !udisk_ftl_metadata_ranges(data_base, erase_bytes, &metadata))
        return false;

    for (size_t i = 0; i < entries; ++i) {
        uint32_t block = i < count ? blocks[i] : (uint32_t)i;
        store_physical_entry(table + 2 * i, metadata.data_begin + block * erase_bytes);
    }
    return true;
}

static bool bad_block(const uint8_t *bitmap, uint32_t block)
{
    return (bitmap[block / 8] & (1u << (block % 8))) != 0;
}

bool udisk_prepare_physical_table(uint32_t data_base, uint32_t erase_bytes,
                                  uint16_t physical_blocks,
                                  const uint8_t bad[UDISK_FTL_BAD_BITMAP_BYTES],
                                  uint8_t table[UDISK_FTL_TABLE_BYTES],
                                  uint32_t *logical_sectors)
{
    const size_t entries = UDISK_FTL_TABLE_BYTES / 2;
    const uint32_t blocks_per_zone = 64, usable_per_zone = 62;
    if (!bad || !logical_sectors || physical_blocks >= entries ||
        (uint64_t)data_base + (uint64_t)physical_blocks * erase_bytes > UINT32_MAX + UINT64_C(1) ||
        !udisk_encode_physical_table(data_base, erase_bytes, NULL, 0, table))
        return false;

    uint32_t end = physical_blocks;
    for (uint32_t slot = 0; slot < end; ++slot) {
        if (!bad_block(bad, slot)) continue;
        do {
            --end;
        } while (end > slot && bad_block(bad, end));
        if (end > slot)
            store_physical_entry(table + 2 * slot, data_base + end * erase_bytes);
    }
    const uint32_t zones = end / blocks_per_zone;
    if (!zones) return false;

    /* Stock stores the physical block count in its final table entry. */
    store_physical_entry(table + UDISK_FTL_TABLE_BYTES - 2, data_base + end * erase_bytes);
    *logical_sectors = zones * usable_per_zone * (erase_bytes / 512) -
                       usable_per_zone * (erase_bytes / 2048);
    return true;
}

static bool write_metadata_range(const struct udisk_metadata_io *io,
                                 uint32_t begin, uint32_t end, uint32_t erase_bytes,
                                 uint8_t marker, const uint8_t *data, size_t bytes)
{
    for (uint32_t address = begin; address < end; address += erase_bytes) {
        const enum udisk_metadata_write_result result =
            io->replace_block(io->context, address, marker, data, bytes);
        if (result != UDISK_METADATA_RETRY)
            return result == UDISK_METADATA_VERIFIED;
    }
    return false;
}

bool udisk_write_ftl_metadata(const struct udisk_metadata_io *io,
                               uint32_t data_base, uint32_t erase_bytes,
                               const uint8_t bad[UDISK_FTL_BAD_BITMAP_BYTES],
                               const uint8_t table[UDISK_FTL_TABLE_BYTES])
{
    struct udisk_ftl_metadata metadata;
    if (!io || !io->replace_block || !bad || !table ||
        !udisk_ftl_metadata_ranges(data_base, erase_bytes, &metadata))
        return false;
    return write_metadata_range(io, metadata.bad_block_begin, metadata.physical_table_begin,
                                erase_bytes, 0xaa, bad, UDISK_FTL_BAD_BITMAP_BYTES) &&
           write_metadata_range(io, metadata.physical_table_begin, metadata.data_begin,
                                erase_bytes, 0xab, table, UDISK_FTL_TABLE_BYTES);
}

/* Installed runtime ARM9 0x020008E4. File lookup and cluster translation
   use the mounted FAT volume. The resulting map is kept in host memory. */
enum udisk_launch_result udisk_build_launch_map(const struct udisk_launch_io *io,
                                                uint32_t sectors_per_cluster,
                                                uint32_t root_sector, uint32_t data_sector,
                                                const char **selected_path,
                                                uint32_t *map, size_t map_capacity,
                                                size_t *map_entries)
{
    static const char *const paths[] = {
        "/autorun1.nds", "/autorun2.nds", "/autorun3.nds", "/xmenu.dat",
    };
    if (!io || !io->find_file || !io->next_cluster || !io->physical_address ||
        !selected_path || !map || !map_entries || sectors_per_cluster < 32)
        return UDISK_LAUNCH_INVALID_INPUT;

    *map_entries = 0;
    *selected_path = NULL;
    uint32_t cluster = 0;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        if (io->find_file(io->context, paths[i], &cluster)) {
            *selected_path = paths[i];
            break;
        }
    }
    if (!*selected_path)
        return UDISK_LAUNCH_FILE_MISSING;

    size_t entries_per_cluster = sectors_per_cluster / 32;
    for (;;) {
        if (map_capacity - *map_entries < entries_per_cluster)
            return UDISK_LAUNCH_MAP_FULL;

        uint32_t sector = cluster < 2 ? root_sector : data_sector + (cluster - 2) * sectors_per_cluster;
        uint32_t logical = sector * 512;
        for (size_t i = 0; i < entries_per_cluster; ++i) {
            uint32_t physical = io->physical_address(io->context, logical);
            if (!*map_entries && physical % 0x4000)
                return UDISK_LAUNCH_UNALIGNED;
            map[(*map_entries)++] = physical;
            logical += 0x4000;
        }

        cluster = io->next_cluster(io->context, cluster);
        if (cluster == UINT32_C(0x0FFFFFFF))
            return UDISK_LAUNCH_READY;
    }
}
