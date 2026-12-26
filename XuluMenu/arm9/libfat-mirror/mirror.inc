// XuluMenu extension for libfat v1.1.5. Update both copies through
// the same cache, including FAT12 entries spanning a sector boundary.
static bool writeLink(PARTITION *p, sec_t base, uint32_t cluster, uint32_t value)
{
    const uint32_t bps = p->bytesPerSector;
    const bool packed = p->filesysType == FS_FAT12;
    const uint32_t pos = packed ? cluster + cluster / 2 : cluster * 2;
    const sec_t s = base + pos / bps;
    const unsigned off = pos % bps;
    if ((pos + 1) / bps >= p->fat.sectorsPerFat)
        return false;
    if (!packed)
        return _FAT_cache_writeLittleEndianValue(p->cache, value & 0xffff, s, off, 2);

    const sec_t next = s + (off + 1 == bps);
    const unsigned tail = (off + 1) % bps;
    uint32_t old;
    if (cluster & 1)
    {
        if (!_FAT_cache_readLittleEndianValue(p->cache, &old, s, off, 1))
            return false;
        value = ((value & 0xfff) << 4) | (old & 15);
    }
    else
    {
        if (!_FAT_cache_readLittleEndianValue(p->cache, &old, next, tail, 1))
            return false;
        value = (value & 0xfff) | ((old & 0xf0) << 8);
    }
    return _FAT_cache_writeLittleEndianValue(p->cache, value & 255, s, off, 1) &&
           _FAT_cache_writeLittleEndianValue(p->cache, value >> 8, next, tail, 1);
}

static bool _FAT_fat_writeFatEntry(PARTITION *p, uint32_t cluster, uint32_t value)
{
    if (cluster < CLUSTER_FIRST || cluster > p->fat.lastCluster || !p->bytesPerSector)
        return false;
    if (p->filesysType == FS_FAT32)
    {
        // libfat has already chosen the active table on FAT32.
        return _FAT_cache_writeLittleEndianValue(p->cache, value,
                                                 p->fat.fatStart + (cluster * 4) / p->bytesPerSector,
                                                 (cluster * 4) % p->bytesPerSector, 4);
    }
    if (p->filesysType != FS_FAT12 && p->filesysType != FS_FAT16)
        return false;
    const sec_t first = p->fat.fatStart, span = p->fat.sectorsPerFat;
    if (!span || first >= p->rootDirStart || span > p->rootDirStart - first)
        return false;
    if (p->rootDirStart - first - span == span && !writeLink(p, first + span, cluster, value))
        return false;
    return writeLink(p, first, cluster, value);
}
