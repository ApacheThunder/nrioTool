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
        // Respect the active FAT on non-mirrored volumes. Only extend
        // writes to a verified pair on an unpartitioned N-Card FAT32 BPB.
        const sec_t first=p->fat.fatStart, span=p->fat.sectorsPerFat;
        const sec_t sector=(cluster * 4) / p->bytesPerSector;
        const unsigned offset=(cluster * 4) % p->bytesPerSector;
        if (sector>=span || p->bytesPerSector!=512) return false;
        uint32_t flags, reserved, tables, length;
        bool mirror = false;
        if (first < p->dataStart && (p->dataStart-first)/2 == span &&
            p->dataStart-first == span*2) {
            if (!_FAT_cache_readLittleEndianValue(p->cache,&reserved,0,14,2) ||
                !_FAT_cache_readLittleEndianValue(p->cache,&tables,0,16,1) ||
                !_FAT_cache_readLittleEndianValue(p->cache,&length,0,36,4) ||
                !_FAT_cache_readLittleEndianValue(p->cache,&flags,0,40,2)) return false;
            mirror = reserved==first && tables==2 && length==span && !(flags&0x80);
        }
        uint32_t previous=0;
        for (unsigned copy=mirror ? 2 : 1; copy; --copy) {
            sec_t s=first+sector+(copy-1)*span;
            uint32_t old;
            if (!_FAT_cache_readLittleEndianValue(p->cache,&old,s,offset,4) ||
                !_FAT_cache_writeLittleEndianValue(p->cache,
                    (old&0xf0000000u) | (value&0x0fffffffu),s,offset,4)) return false;
            previous=old & 0x0fffffff;
        }
        // The menu can power off without an unmount. Keep the free count
        // in the same libfat cache as allocation changes on our FAT32 BPB.
        if (mirror && first==32 && (!previous != !(value&0x0fffffff))) {
            uint32_t info,signature,freeCount;
            if (!_FAT_cache_readLittleEndianValue(p->cache,&info,0,48,2)) return false;
            if (info!=1) return true;
            if (!_FAT_cache_readLittleEndianValue(p->cache,&signature,info,484,4)) return false;
            if (signature!=0x61417272) return true;
            if (!_FAT_cache_readLittleEndianValue(p->cache,&freeCount,info,488,4)) return false;
            if (freeCount<p->fat.lastCluster) {
                if (previous) ++freeCount;
                else if (freeCount) --freeCount;
                else freeCount=UINT32_MAX;
                if (!_FAT_cache_writeLittleEndianValue(p->cache,freeCount,info,488,4)) return false;
            }
        }
        return true;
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
