// Bounded, read-through FAT write combining for a new menu staging file.
// Raw sector tools and ordinary mounts do not enter this mode.
#pragma once
#include "fat-mirror.h"

struct nrio_menu_fat {
    uint32_t sector, data[128];
    bool active, dirty, failed;
};

static inline bool nrio_menu_flush(struct nrio_menu_fat *cache,const struct nrio_fat_pair *pair,
                                   nrio_pair_reader rd,nrio_pair_writer wr)
{
    if (cache->failed) return false;
    if (!cache->dirty) return true;
    static uint32_t check[128];
    uint32_t sector=cache->sector;
    cache->dirty=false;
    if (!nrio_pair_write(pair,sector,1,cache->data,rd,wr) ||
        !rd(sector,1,check) || memcmp(check,cache->data,512)) {
        cache->failed=true;
        return false;
    }
    return true;
}

static inline bool nrio_menu_read(struct nrio_menu_fat *cache,uint32_t sector,
                                  uint32_t count,void *dst,nrio_pair_reader rd)
{
    if (cache->failed || !rd(sector,count,dst)) return false;
    if (cache->dirty && sector<=cache->sector && cache->sector-sector<count)
        memcpy((uint8_t*)dst+512*(cache->sector-sector),cache->data,512);
    return true;
}

static inline bool nrio_menu_write(struct nrio_menu_fat *cache,const struct nrio_fat_pair *pair,
        uint32_t sector,uint32_t count,const void *src,nrio_pair_reader rd,nrio_pair_writer wr)
{
    if (cache->failed || !src || !count || count>UINT32_MAX-sector) return false;
    if (!pair->length || sector>=pair->data)
        return wr(sector,count,src);
    const uint8_t *data=src;
    static uint32_t prior[128];
    // A dirty libfat page also contains clean neighbouring sectors. Do
    // not replay them as separate NAND updates. Only libfat's primary
    // allocation table drives mirror updates on this mounted path.
    for (;count && sector<pair->data;--count,++sector,data+=512) {
        bool primary=sector>=pair->start && sector<pair->start+pair->length;
        if (sector>=pair->start+pair->length && sector<pair->start+2*pair->length)
            continue;
        if (!nrio_menu_read(cache,sector,1,prior,rd)) return false;
        if (!memcmp(prior,data,512)) continue;
        if (cache->active && primary) {
            if (cache->dirty && cache->sector!=sector && !nrio_menu_flush(cache,pair,rd,wr)) return false;
            cache->sector=sector;
            memcpy(cache->data,data,512);
            cache->dirty=true;
        } else {
            if (!nrio_menu_flush(cache,pair,rd,wr) ||
                !nrio_pair_write(pair,sector,1,data,rd,wr)) return false;
        }
    }
    return !count || wr(sector,count,data);
}
