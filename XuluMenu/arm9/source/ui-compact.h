// Included inside namespace ui. Keep the glyph bytes exactly as generated.
// Groups store the first code point and byte offset, then two byte deltas.
struct ExtraIndex {
    struct Group { uint32_t point,offset; uint16_t first,count; };
    static constexpr unsigned size=sizeof(extraPoints)/sizeof(*extraPoints);
    Group groups[size/32+64]{};
    uint8_t delta[size]{},advance[size]{};
    unsigned used=0;
    constexpr ExtraIndex() {
        for (unsigned i=0;i<size;i++) {
            if (!i || groups[used-1].count==32 || extraPoints[i]-extraPoints[i-1]>255) {
                groups[used++]={extraPoints[i],extraOffsets[i],uint16_t(i),1};
            } else {
                delta[i]=extraPoints[i]-extraPoints[i-1];
                advance[i]=extraOffsets[i]-extraOffsets[i-1];
                groups[used-1].count++;
            }
        }
    }
    constexpr unsigned find(unsigned c) const {
        unsigned lo=0,hi=used;
        while (lo<hi) {
            unsigned mid=(lo+hi)/2;
            if (groups[mid].point<=c) lo=mid+1;
            else hi=mid;
        }
        if (!lo) return ~0u;
        const Group &g=groups[lo-1];
        unsigned point=g.point,off=g.offset;
        for(unsigned i=g.first;i<g.first+g.count;i++) {
            point+=delta[i];
            off+=advance[i];
            if (point==c) return off;
        }
        return ~0u;
    }
};
inline constexpr ExtraIndex compact{};
constexpr bool validIndex() {
    if (ExtraIndex::size>65535 || compact.find(0x25a1)==~0u) return false;
    for(unsigned i=1;i<ExtraIndex::size;i++)
        if(extraOffsets[i]-extraOffsets[i-1]>255) return false;
    return true;
}
static_assert(validIndex(),"Invalid compact glyph index");
