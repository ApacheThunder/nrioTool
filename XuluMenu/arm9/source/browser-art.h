#pragma once
#include <stdint.h>
#include "native/launch-spinner.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace browser {
using Pixel = uint16_t;
constexpr int width=256, height=192, pixels=width*height, rows=4;
constexpr Pixel rgb(int r,int g,int b) { return 0x8000 | r | (g<<5) | (b<<10); }
// All visible pixels have bit 15 set, including opaque black.
constexpr Pixel transparent=0;
constexpr Pixel white=0xffff, navy=rgb(2,5,10), ice=rgb(23,28,31), gold=rgb(31,25,7);
enum Color { Message, Head, HeadText, Box, Foot, FootText, Track, Thumb, Accent, Count };

// Stock XMenu subtracts the second RGB triplet, then adds the first,
// saturating twice. The two colors are not text/background pairs.
inline Pixel shade(Pixel src, Pixel add, Pixel subtract=0) {
    unsigned result=0x8000;
    for (int shift=0;shift<15;shift+=5) {
        int n=((src>>shift)&31)-((subtract>>shift)&31);
        n=(n<0?0:n)+((add>>shift)&31);
        result|=(n>31?31:n)<<shift;
    }
    return result;
}

struct Skin {
    Pixel colors[Count]={white, rgb(2,7,14), white, rgb(5,14,23), rgb(2,7,14),
                         ice, rgb(6,14,21), ice, rgb(4,26,30)};
    Pixel wait[9]=XULU_WAIT_COLORS;
    bool legacy=false;
    alignas(4) Pixel top[pixels], bottom[pixels];
    Pixel *alternate=nullptr;
    const Pixel *desktop=bottom;
    Skin()=default;
    Skin(const Skin &)=delete;
    Skin &operator=(const Skin &)=delete;
    ~Skin() { free(alternate); }
    void flip() {
        desktop=(alternate && desktop==bottom)?alternate:bottom;
    }

    void useXMenu() {
        if (legacy) return;
        const Pixel defaults[Count]={white,rgb(0,0,15),rgb(25,25,0),rgb(16,16,16),
            rgb(0,0,15),rgb(25,25,0),rgb(0,8,0),rgb(8,0,8),rgb(25,0,0)};
        memcpy(colors,defaults,sizeof(colors));
        legacy=true;
    }
    void readColors(FILE *f) {
        const char *names[]={"MSGCOLOR","HEADCOLOR1","HEADCOLOR2","BOXCOLOR",
            "BOTTCOLOR1","BOTTCOLOR2","SCROCOLOR1","SCROCOLOR2","SCROCOLOR3","WAITICO"};
        unsigned seen[Count+1]={};
        int section=-1;
        char buf[128];
        // Read complete lines so a long comment cannot become a setting.
        for (int line=0;line<4096 && fgets(buf,sizeof(buf),f);++line) {
            if (!strchr(buf,'\n') && !feof(f)) {
                while (fgets(buf,sizeof(buf),f) && !strchr(buf,'\n')) {}
                continue;
            }
            char *p=buf;
            if (!line && !strncmp(p,"\xef\xbb\xbf",3)) p+=3;
            p+=strspn(p," \t");
            if (*p=='[') {
                section=-1;
                char *end=strchr(++p,']');
                if (!end) continue;
                p+=strspn(p," \t");
                while (end>p && (end[-1]==' ' || end[-1]=='\t')) --end;
                *end=0;
                for (int i=0;i<=Count;++i) if (!strcasecmp(names[i],p)) section=i;
                continue;
            }
            if (section<0 || !*p) continue;
            const char *keys="RGB";
            const char *key=strchr(keys,*p&~32);
            if (!key || !*key) continue;
            ++p;
            unsigned index=0;
            if (section==Count) {
                if (*p<'1' || *p>'9') continue;
                index=*p++-'1';
            }
            p+=strspn(p," \t");
            if (*p++!='=') continue;
            char *end;
            long n=strtol(p,&end,10);
            if (end==p || n<0 || n>31) continue;
            end+=strspn(end," \t\r\n");
            if (*end && *end!=';' && *end!='#') continue;
            unsigned component=key-keys, bit=1u<<(3*index+component);
            if (seen[section]&bit) continue;
            seen[section]|=bit;
            useXMenu();
            Pixel &color=section==Count?wait[index]:colors[section];
            int shift=component*5;
            color=(color&~(31<<shift))|(n<<shift);
        }
        // The starter XMenu reads SCROCOLOR1, 2, 3 in that order into a single
        // destination, channel by channel. The other two slots stay fixed.
        if (legacy) {
            for (int s=Thumb;s<=Accent;++s) for (int i=0;i<3;++i) {
                if (!(seen[s]&(1u<<i))) continue;
                unsigned mask=31u<<(5*i);
                colors[Track]=(colors[Track]&~mask)|(colors[s]&mask);
            }
            colors[Thumb]=rgb(8,0,8);
            colors[Accent]=rgb(25,0,0);
        }
    }
};

inline uint16_t word(const uint8_t *p) { return p[0]|(p[1]<<8); }
inline uint32_t dword(const uint8_t *p) { return word(p)|(uint32_t(word(p+2))<<16); }
inline Pixel bgr(const uint8_t *p) { return rgb(p[2]>>3,p[1]>>3,p[0]>>3); }

// The stock decoder at 0x0200304c carries discarded channel bits into the
// next pixel, including across rows. Process in screen order, top to bottom.
inline Pixel stockPixel(const uint8_t *p,unsigned carry[3]) {
    unsigned value=0x8000;
    for (int i=0;i<3;++i) {
        unsigned channel=p[2-i]+carry[i];
        carry[i]=channel&7;
        value|=(channel>255?31:channel>>3)<<(5*i);
    }
    return value;
}

inline bool bitmap(FILE *f, Pixel *out) {
    uint8_t h[54],line[1024];
    if (fread(h,1,sizeof(h),f)!=sizeof(h) || h[0]!='B' || h[1]!='M' ||
        word(h+26)!=1 || dword(h+30)!=0) return false;
    uint32_t off=dword(h+10),dib=dword(h+14),wide=dword(h+18),tall=dword(h+22);
    bool inverted=tall>>31;
    if (inverted) tall=0u-tall;
    if (dib<40 || dib>124 || off<14+dib || off>65536 ||
        wide<width || tall<height || wide>16384 || tall>16384) return false;
    int bits=word(h+28);
    if (bits!=8 && bits!=16 && bits!=24 && bits!=32) return false;
    uint8_t pal[256][4];
    unsigned count=dword(h+46);
    if (!count) count=256;
    if (bits==8) {
        if (count>256 || off<14+dib+4*count || fseek(f,14+dib,SEEK_SET) ||
            fread(pal,4,count,f)!=count) return false;
    }
    unsigned stride=(wide*(bits/8)+3)&~3u;
    // Bottom-up BMPs have to be converted in screen order for the carry.
    // Batch reads so a standard 24-bit skin needs 12 seeks instead of 192.
    unsigned carry[3]={};
    unsigned rowBytes=width*(bits/8);
    uint8_t *batch=stride==rowBytes?(uint8_t *)malloc(16*rowBytes):nullptr;
    unsigned lines=batch?16:1;
    uint8_t *data=batch?batch:line;
    bool ok=true;
    for (unsigned y=0;y<height && ok;y+=lines) {
        unsigned source=inverted?y:tall-y-lines;
        if (fseek(f,off+source*stride,SEEK_SET) ||
            fread(data,rowBytes,lines,f)!=lines) { ok=false; break; }
        for (unsigned j=0;j<lines && ok;++j) {
            Pixel *dst=out+(y+j)*width;
            const uint8_t *p=data+(inverted?j:lines-1-j)*rowBytes;
            for (int x=0;x<width;++x,p+=bits/8) {
                if (bits==8) {
                    if (*p>=count) { ok=false; break; }
                    dst[x]=stockPixel(pal[*p],carry);
                } else if (bits==24) dst[x]=stockPixel(p,carry);
                else if (bits==16) {
                    unsigned n=word(p);
                    dst[x]=rgb((n>>10)&31,(n>>5)&31,n&31);
                } else dst[x]=bgr(p);
            }
        }
    }
    free(batch);
    return ok;
}

// DS banner offsets and DSi sequence tokens follow GBATEK, DS Cartridge Icon/Title.
inline uint16_t bannerCRC(const uint8_t *p, unsigned length) {
    uint16_t crc=0xffff;
    while (length--) {
        crc^=*p++;
        for (int i=0;i<8;++i) crc=(crc>>1)^((crc&1)?0xa001:0);
    }
    return crc;
}

struct Banner {
    uint8_t base[0x840], anim[0x1180];
    char title[3][385];
    uint16_t frame;
    unsigned index, left;
    bool valid, folder, damaged;
    uint8_t unit, gameCode[4], revision;
    bool nand;
    const char *platform() const {
        switch (unit) {
            case 0xfe: return "GBA";
            case 0: return "NDS";
            case 2: return "DSi-E";
            case 3: return "DSI";
            default: return nullptr;
        }
    }
    const char *fallback() const {
        if (folder) return "Directory";
        return damaged?"Invalid banner":"No banner";
    }
    void reset(bool dir) {
        folder=dir; unit=0xff; revision=0; nand=false; memset(gameCode,0,4); valid=damaged=false; frame=index=left=0;
        memset(title,0,sizeof(title));
    }
    void load(FILE *f) {
        reset(false);
        damaged=true;
        // Read the system byte and banner offset together. The banner
        // version alone cannot tell a DS title from a DSi-enhanced one.
        uint8_t header[0x98];
        if (fseek(f,0,SEEK_SET) || fread(header,1,sizeof(header),f)!=sizeof(header)) return;
        unit=header[0x12];
        revision=header[0x1e];
        nand=header[0x96] || header[0x97];
        memcpy(gameCode,header+12,sizeof(gameCode));
        uint32_t off=dword(header+0x68);
        if (!off) { damaged=false; return; }
        if (off<0x200 || off>0x7fff0000) return;
        readBanner(f,off);
    }
    // Caller resets the banner first. Theme files start directly at byte zero.
    void readBanner(FILE *f,uint32_t off) {
        if (fseek(f,off,SEEK_SET) ||
            fread(base,1,sizeof(base),f)!=sizeof(base)) return;
        unsigned version=word(base);
        if (version!=1 && version!=2 && version!=3 && version!=0x103) return;
        // The base checksum covers the icon, palette and all six DS titles.
        if (word(base+2)!=bannerCRC(base+32,0x820)) return;
        damaged=false;
        valid=true;
        // Prefer English, then Japanese, then the remaining CRC-checked titles.
        const unsigned order[]={1,0,2,3,4,5};
        const uint8_t *s=nullptr;
        for (unsigned lang:order) {
            const uint8_t *candidate=base+0x240+256*lang;
            for (unsigned i=0;i<128;++i) {
                unsigned c=word(candidate+2*i);
                if (!c || c==0xffff) break;
                if (c>32 && c!=0x3000) { s=candidate; break; }
            }
            if (s) break;
        }
        for (unsigned i=0,r=0,c=0;s && i<128 && r<3;++i) {
            unsigned ch=word(s+2*i);
            if (!ch || ch==0xffff) break;
            if (ch=='\n') { ++r; c=0; continue; }
            if (ch<32) continue;
            if (ch>=0xd800 && ch<=0xdfff) {
                unsigned low=i<127?word(s+2*i+2):0;
                if (ch<0xdc00 && low>=0xdc00 && low<0xe000) {
                    ch=0x10000+((ch-0xd800)<<10)+(low-0xdc00);
                    ++i;
                } else ch=0xfffd;
            }
            unsigned n=ch<128?1:ch<2048?2:ch<65536?3:4;
            if (c+n>=sizeof(title[r])) { c=sizeof(title[r]); continue; }
            if (n==1) title[r][c++]=ch;
            else {
                title[r][c++]=(n==2?0xc0:n==3?0xe0:0xf0)|(ch>>(6*(n-1)));
                while (--n) title[r][c++]=0x80|((ch>>(6*(n-1)))&63);
            }
        }
        if (version==0x103 && !fseek(f,off+0x1240,SEEK_SET) &&
            fread(anim,1,sizeof(anim),f)==sizeof(anim) &&
            word(base+8)==bannerCRC(anim,sizeof(anim))) {
            uint16_t first=word(anim+0x1100);
            if (first&255) { frame=first; left=first&255; }
        }
    }
    bool tick() {
        if (!left || --left) return false;
        index=(index+1)%64;
        if (!anim[0x1100+2*index]) index=0;
        uint16_t next=word(anim+0x1100+2*index);
        bool changed=(next>>8)!=(frame>>8);
        frame=next; left=frame&255;
        return changed;
    }
    Pixel pixel(int x,int y) const {
        if (!valid) {
            if (folder) {
                if (x>=2 && x<30 && y>=10 && y<27) return y==10?white:gold;
                if (x>=2 && x<15 && y>=6 && y<10) return rgb(30,16,3);
            } else if (damaged) {
                // Cartridge silhouette with a clipped corner and amber warning.
                if (x<3 || x>28 || y<2 || y>29 || x-y>20) return transparent;
                if (y>=26 && x>=8 && x<24) return x%3?gold:navy;
                if (y>=6 && y<=22 && 2*abs(x-16)<=y-5) {
                    if (x>=15 && x<=17 && ((y>=12 && y<=16) || y==19 || y==20)) return navy;
                    return gold;
                }
                return navy;
            } else if (x>=6 && x<26 && y>=3 && y<29) {
                return (y%5==0 && x>=10 && x<22)?white:rgb(6,15,23);
            }
            return transparent;
        }
        const uint8_t *tiles=base+32,*pal=base+0x220;
        if (frame) {
            tiles=anim+512*((frame>>8)&7);
            pal=anim+0x1000+32*((frame>>11)&7);
            if (frame&0x4000) x=31-x;
            if (frame&0x8000) y=31-y;
        }
        unsigned pos=((y/8)*4+x/8)*64+(y%8)*8+x%8;
        unsigned n=(tiles[pos/2]>>((pos&1)*4))&15;
        return n?0x8000|word(pal+2*n):transparent;
    }
};

enum ThemePart { Settings=1, Upper=2, Lower=4, Alternate=8, Icons=16 };
// The same paths are used by stock XMenu. FAT lookup is case insensitive.
inline unsigned loadTheme(Skin &skin,const char *folder,Banner *icons=nullptr,bool startup=false) {
    const char *files[]={"GLOBAL.INI","C_FILE.BMP","DESKTOP.BMP","DESKTOP2.BMP",
                         "FOLDER.BIN","PLACEHOLDER.BIN","INVALID.BIN"};
    unsigned loaded=0;
    for (int i=0;i<(startup?3:icons?7:4);++i) {
        if (i>=4) icons[i-4].reset(false);
        char path[160];
        int n=snprintf(path,sizeof(path),"%s/%s",folder,files[i]);
        if (n<0 || n>=int(sizeof(path))) continue;
        FILE *f=fopen(path,"rb");
        if (!f) continue;
        if (i>=4) {
            Banner &icon=icons[i-4];
            icon.readBanner(f,0);
            if (icon.valid) loaded|=Icons;
        } else if (!i) {
            skin.readColors(f);
            if (skin.legacy) loaded|=Settings;
        } else if (i==3) {
            // Allocate only when DESKTOP2.BMP exists. A bad optional image
            // must never damage the primary backdrop or break navigation.
            Pixel *extra=(Pixel *)malloc(sizeof(skin.bottom));
            if (extra && bitmap(f,extra)) {
                skin.alternate=extra;
                loaded|=Alternate;
            } else free(extra);
        } else if (bitmap(f,i==1?skin.top:skin.bottom)) {
            skin.useXMenu();
            loaded|=i==1?Upper:Lower;
        }
        fclose(f);
    }
    return loaded;
}
}
