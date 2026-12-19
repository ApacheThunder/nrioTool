#pragma once
#include <stdint.h>
#include <stdio.h>
#include <time.h>

namespace browser {
// The FAT size field is 32-bit, but even a 4 GiB volume exceeds that limit.
constexpr uint64_t unknownSpace=UINT64_MAX;
inline uint64_t availableBytes(uint64_t blocks,uint64_t available,uint32_t unit) {
    if (!unit || !blocks || available>blocks || available>UINT32_MAX)
        return unknownSpace;
    return available*unit;
}

// Bound labels to ten columns and avoid rounding a value up to the next unit.
inline void formatBytes(char (&out)[16],uint64_t bytes) {
    if (bytes==unknownSpace) { snprintf(out,sizeof(out),"--"); return; }
    if (bytes<1024) {
        snprintf(out,sizeof(out),"%u B",unsigned(bytes));
        return;
    }
    const char *units[]={"KiB","MiB","GiB","TiB"};
    unsigned shift=10;
    while (shift<40 && (bytes>>(shift+10))) shift+=10;
    const char *unit=units[shift/10-1];
    uint64_t wholeUnits=bytes>>shift;
    unsigned whole=unsigned(wholeUnits);
    unsigned fraction=unsigned(((bytes-(wholeUnits<<shift))*100)>>shift);
    if (whole>=100) fraction-=fraction%10;
    if (!fraction) snprintf(out,sizeof(out),"%u %s",whole,unit);
    else if (fraction%10==0) snprintf(out,sizeof(out),"%u.%u %s",whole,fraction/10,unit);
    else snprintf(out,sizeof(out),"%u.%02u %s",whole,fraction,unit);
}

inline void formatClock(char (&out)[20],time_t now,bool twelve=false) {
    struct tm t;
    // libnds publishes the console's local wall clock as a timezone-free epoch.
    if (!gmtime_r(&now,&t) || t.tm_year<100 || t.tm_year>199) {
        snprintf(out,sizeof(out),"---- -- -- --:--:--");
        return;
    }
    unsigned hour=t.tm_hour;
    if (twelve) hour=(hour+11)%12+1;
    const unsigned values[]={unsigned(t.tm_year-100),unsigned(t.tm_mon+1),
        unsigned(t.tm_mday),hour,unsigned(t.tm_min),unsigned(t.tm_sec)};
    out[0]='2'; out[1]='0';
    for (int i=0;i<6;++i) {
        out[2+i*3]='0'+values[i]/10;
        out[3+i*3]='0'+values[i]%10;
        out[4+i*3]="-- ::"[i]; // The last separator is the terminating NUL.
    }
    if (twelve) {
        out[16]=' '; out[17]=t.tm_hour<12?'A':'P'; out[18]='M';
    }
}
}
