// Last resort on 128-page NAND. Both 64 KiB tables fit in the two
// standard 128 KiB slots. Never call the single-slot eraser twice.
static enum xulu_slot_result publish_shared_pair(const struct xulu_slot_io *io,
    uint32_t at,uint32_t base,uint64_t end,const uint32_t *map,uint32_t slots[2])
{
    enum { step=XULU_RETAIL_SLOT_STEP, block=2*step, page=XULU_MAP_PAGE_BYTES };
    static uint32_t data[WORDS], spare[SPARE];
    if(at<XULU_RETAIL_FIRST_SLOT || at>XULU_RETAIL_END_SLOTS-block || at%block)
        return XULU_SLOT_INVALID;
    enum xulu_slot_result status=check_old_map_block(io,at,block,base,end,data,spare);
    if(status!=XULU_SLOT_OK)return status;
    for(unsigned pass=0;pass<2;pass++){
        bool same=true;
        for(unsigned i=0;i<2;i++)
            for(unsigned off=0;off<XULU_RETAIL_TABLE_BYTES;off+=page){
                if(!io->read(io->context,at+i*step+off,data,spare))return XULU_SLOT_VERIFY_READ;
                if(memcmp(data,map+(i*XULU_RETAIL_TABLE_BYTES+off)/4,page) || !erased(spare,SPARE))
                    same=false;
            }
        if(same){
            slots[0]=at;slots[1]=at+step;
            return XULU_SLOT_OK;
        }
        if(pass)return XULU_SLOT_VERIFY_MISMATCH;
        // Only reclaim a fully recognized game map with erased spare
        // bytes. Refuse any reserved metadata, including bad-block tags.
        for(unsigned off=0;off<block;off+=page){
            if(!io->read(io->context,at+off,data,spare))return XULU_SLOT_SCAN_READ;
            if(!erased(spare,SPARE))return XULU_SLOT_UNKNOWN_CONTENT;
        }
        if(!io->erase(io->context,at))return XULU_SLOT_ERASE_COMMAND;
        for(unsigned off=0;off<block;off+=page){
            if(!io->read(io->context,at+off,data,spare))return XULU_SLOT_ERASE_READ;
            if(!erased(data,WORDS)||!erased(spare,SPARE))return XULU_SLOT_ERASE_NOT_BLANK;
        }
        for(unsigned i=0;i<2;i++)
            for(unsigned off=0;off<XULU_RETAIL_TABLE_BYTES;off+=page)
                if(!io->program(io->context,at+i*step+off,map+(i*XULU_RETAIL_TABLE_BYTES+off)/4))
                    return XULU_SLOT_PROGRAM;
    }
    return XULU_SLOT_VERIFY_MISMATCH;
}

// Choose both destinations before writing. Only entire, recognizable map
// blocks can be recycled. A failed scan or a half-written pair cannot launch.
enum xulu_slot_result xulu_publish_pair(const struct xulu_slot_io *io,
    uint32_t erase_bytes, uint32_t base, uint64_t end, const uint32_t *map, uint32_t slots[2])
{
    enum { per = XULU_RETAIL_TABLE_BYTES / 4, first = XULU_RETAIL_FIRST_SLOT };
    if (!io || !io->read || !io->program || !io->erase || !slots || !map ||
        (erase_bytes!=0x20000 && erase_bytes!=0x40000) ||
        base<XULU_RETAIL_END_SLOTS || end<=base) return XULU_SLOT_INVALID;
    slots[0]=slots[1]=0;
    for (unsigned i=0;i<2*per;i++)
        if (!valid_map_address(map[i],base,end)) return XULU_SLOT_INVALID;
    static uint32_t data[WORDS], spare[SPARE];
    unsigned cost[8][2], n=(XULU_RETAIL_END_SLOTS-first)/erase_bytes;
    for (unsigned i=0;i<n;i++) {
        uint32_t at=first+i*erase_bytes;
        cost[i][0]=cost[i][1]=100;
        enum xulu_slot_result r=check_old_map_block(io,at,erase_bytes,base,end,data,spare);
        if (r==XULU_SLOT_SCAN_READ) return r;
        if (r!=XULU_SLOT_OK) continue;
        bool blank=true, match[2]={true,true};
        for (unsigned off=0;off<erase_bytes;off+=XULU_MAP_PAGE_BYTES) {
            if (!io->read(io->context,at+off,data,spare)) return XULU_SLOT_SCAN_READ;
            if (!erased(data,WORDS) || !erased(spare,SPARE)) blank=false;
            if (off<XULU_RETAIL_TABLE_BYTES)
                for (unsigned j=0;j<2;j++)
                    if (memcmp(data,map+per*j+off/4,sizeof data)) match[j]=false;
        }
        for (unsigned j=0;j<2;j++) cost[i][j]=match[j]?0:blank?1:3;
    }
    unsigned best=100, pick[2]={0};
    for (unsigned i=0;i<n;i++) for (unsigned j=0;j<n;j++) {
        unsigned score=cost[i][0]+cost[j][1];
        if (i!=j && score<best) { best=score; pick[0]=i; pick[1]=j; }
    }
    if (best==100) {
        if (erase_bytes==2*XULU_RETAIL_SLOT_STEP) {
            for (unsigned i=0;i<n;i++) if (cost[i][0]<100)
                return publish_shared_pair(io,first+i*erase_bytes,base,end,map,slots);
        }
        return XULU_SLOT_UNKNOWN_CONTENT;
    }
    for (unsigned j=0;j<2;j++) {
        enum xulu_slot_result r=xulu_publish_stock_slot(io,first+pick[j]*erase_bytes,
            erase_bytes,base,end,map+per*j,per);
        if (r!=XULU_SLOT_OK) return r;
    }
    for (unsigned j=0;j<2;j++) slots[j]=first+pick[j]*erase_bytes;
    return XULU_SLOT_OK;
}
