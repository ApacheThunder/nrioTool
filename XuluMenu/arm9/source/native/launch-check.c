#include "launch-check.h"

#include <string.h>

static uint32_t le(const uint8_t *p, unsigned n)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < n; ++i) v |= (uint32_t)p[i] << (i * 8);
    return v;
}

static bool bpb(const uint8_t *b)
{
    return b[510] == 0x55 && b[511] == 0xaa && (b[0] == 0xeb || b[0] == 0xe9) &&
           le(b + 11, 2) == 512 && b[13] && !(b[13] & (b[13] - 1)) &&
           le(b + 14, 2) && (b[16] == 1 || b[16] == 2);
}

static bool fat_partition(uint8_t type)
{
    return type == 1 || type == 4 || type == 6 || type == 0xe || type == 0xb || type == 0xc;
}

enum nrio_launch_chain_result nrio_walk_launch_chain(nrio_launch_read read,
    nrio_launch_continue more, nrio_launch_visit visit, void *context, uint32_t cluster, uint32_t bytes,
    struct nrio_launch_chain *out)
{
    uint8_t buf[512];
    uint32_t base = 0, partition_sectors = 0;
    memset(out, 0, sizeof(*out));
    if (!bytes || !read(context, 0, buf)) return NRIO_LAUNCH_CHAIN_IO;
    if (!bpb(buf)) {
        if (buf[510] != 0x55 || buf[511] != 0xaa) return NRIO_LAUNCH_CHAIN_LAYOUT;
        for (unsigned i = 0; i < 4; ++i) {
            const uint8_t *p = buf + 446 + i * 16;
            if (!fat_partition(p[4])) continue;
            if (base) return NRIO_LAUNCH_CHAIN_LAYOUT; /* ambiguous volume */
            base = le(p + 8, 4);
            partition_sectors = le(p + 12, 4);
            if (!base || !partition_sectors) return NRIO_LAUNCH_CHAIN_LAYOUT;
        }
        if (!base) return NRIO_LAUNCH_CHAIN_LAYOUT;
        if (!read(context, base, buf)) return NRIO_LAUNCH_CHAIN_IO;
        if (!bpb(buf)) return NRIO_LAUNCH_CHAIN_LAYOUT;
    }
    const uint32_t spc = buf[13], reserved = le(buf + 14, 2);
    const unsigned fats = buf[16];
    const uint32_t entries = le(buf + 17, 2);
    const uint32_t total16 = le(buf + 19, 2), fat16 = le(buf + 22, 2);
    const uint32_t total = total16 ? total16 : le(buf + 32, 4);
    const uint32_t fatlen = fat16 ? fat16 : le(buf + 36, 4);
    const uint64_t data = (uint64_t)reserved + (uint64_t)fats * fatlen + (entries + 15) / 16;
    if (data >= total || (uint64_t)base + total > UINT32_MAX ||
        (partition_sectors && total > partition_sectors) || !fatlen) return NRIO_LAUNCH_CHAIN_LAYOUT;
    uint32_t clusters = (total - data) / spc;
    if (spc < NRIO_LAUNCH_CHUNK / 512 || !clusters || clusters >= 0x0ffffff5)
        return NRIO_LAUNCH_CHAIN_LAYOUT;
    // The number of data clusters determines the FAT type, not its label.
    const unsigned bits = clusters < 4085 ? 12 : clusters < 65525 ? 16 : 32;
    const uint32_t reserved_cluster = bits == 12 ? 0xff0 : bits == 16 ? 0xfff0 : 0x0ffffff0;
    const uint32_t fat_bytes = ((clusters + 2) * (uint64_t)bits + 7) / 8;
#ifdef XULU_BRIDGE
    const bool short_legacy = false; // Keep the pinned recovery firmware unchanged.
#else
    // ExpressCard and MK5 GIGA stock FAT16 images advertise 108 more
    // entries than either FAT contains. Only walk existing chains inside
    // the common table extent. Never infer links from the following FAT.
    const bool short_legacy = !base && bits == 16 &&
        total == 3978944 && spc == 128 && reserved == 14 && fats == 2 &&
        entries == 2048 && fat16 == 121 && !memcmp(buf + 54, "FAT16   ", 8);
#endif
    if (short_legacy) clusters = fatlen * 256 - 2;
    if ((bits != 32 && (!fat16 || !entries)) || (bits == 32 && (fat16 || entries)) ||
        (!short_legacy && (uint64_t)fatlen * 512 < fat_bytes)) return NRIO_LAUNCH_CHAIN_LAYOUT;
    unsigned active = 0;
    if (bits == 32 && (buf[40] & 0x80)) {
        active = buf[40] & 0xf;
        if (active >= fats) return NRIO_LAUNCH_CHAIN_LAYOUT;
    }

    const uint32_t needed = (bytes - 1) / (spc * 512u) + 1;
    out->fat_bits = bits;
    out->cluster_sectors = spc;
    out->needed = needed;
    out->next_cluster = cluster;
    if (needed > clusters) {
        out->issue = NRIO_CHAIN_SHORT;
        return NRIO_LAUNCH_CHAIN_INVALID;
    }
    uint32_t cached = UINT32_MAX;
    // Stock XMenu emits every cluster up to end-of-chain, even when the
    // last allocation extends past EOF. The map and volume bound the walk.
    const uint32_t limit = NRIO_LAUNCH_MAX / (spc / (NRIO_LAUNCH_CHUNK / 512));
    for (uint32_t i = 0; i < limit && i < clusters; ++i) {
        if (more && !more(context)) return NRIO_LAUNCH_CHAIN_CANCELLED;
        if (cluster < 2 || cluster - 2 >= clusters || cluster >= reserved_cluster) {
            out->issue = cluster >= reserved_cluster + 8
                         ? NRIO_CHAIN_SHORT : NRIO_CHAIN_BAD_LINK;
            return NRIO_LAUNCH_CHAIN_INVALID;
        }
        const uint32_t sector = base + (uint32_t)data + (cluster - 2) * spc;
        if (!i) out->first_sector = sector;
        if (!i || sector != out->last_sector + spc) ++out->runs;
        out->last_sector = sector;
        if (visit && !visit(context, sector, spc)) {
            out->issue = NRIO_CHAIN_LIMIT;
            return NRIO_LAUNCH_CHAIN_INVALID;
        }
        const uint32_t offset = bits == 12 ? cluster + cluster / 2 : cluster * (bits / 8);
        const uint32_t at = base + reserved + active * fatlen + offset / 512;
        out->fat_sector = at;
        out->last_cluster = cluster;
        if (cached != at) {
            if (!read(context, at, buf)) return NRIO_LAUNCH_CHAIN_IO;
            if (short_legacy) {
                uint8_t mirror[512];
                if (!read(context, at + fatlen, mirror)) return NRIO_LAUNCH_CHAIN_IO;
                if (memcmp(buf, mirror, sizeof mirror)) return NRIO_LAUNCH_CHAIN_INVALID;
            }
            cached = at;
        }
        if (bits == 12) {
            // Two 12-bit entries share three bytes. An entry may span two sectors.
            const unsigned index = offset % 512;
            uint32_t value = buf[index];
            if (index == 511) {
                if (!read(context, at + 1, buf)) return NRIO_LAUNCH_CHAIN_IO;
                cached = at + 1;
            }
            value |= (uint32_t)buf[(index + 1) % 512] << 8;
            cluster = (value >> ((cluster & 1) ? 4 : 0)) & 0xfff;
        } else {
            cluster = le(buf + offset % 512, bits / 8);
            if (bits == 32) cluster &= 0x0fffffff;
        }
        out->visited = i + 1;
        out->next_cluster = cluster;
        if (cluster >= reserved_cluster + 8) {
            if (out->visited >= needed) return NRIO_LAUNCH_CHAIN_OK;
            out->issue = NRIO_CHAIN_SHORT;
            return NRIO_LAUNCH_CHAIN_INVALID;
        }
    }
    out->issue = NRIO_CHAIN_LIMIT;
    return NRIO_LAUNCH_CHAIN_INVALID;
}

enum nrio_launch_chain_result nrio_check_launch_chain(nrio_launch_read read,
    nrio_launch_continue more, void *context, uint32_t cluster, uint32_t bytes,
    struct nrio_launch_chain *out)
{
    return nrio_walk_launch_chain(read, more, NULL, context, cluster, bytes, out);
}
