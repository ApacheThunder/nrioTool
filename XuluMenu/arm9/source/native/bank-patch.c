// Stock XMenu's selector-4 patch layout, with all offsets checked before use.
// The two payloads are read from the user's own stock menu at launch time.
#include "banked.h"
#include "sdk5-layout.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

enum {
    ARM7_BASE = 0x02380000,
    WRAM = 0x037f8000,
    WORKER = 0x027fce00,
    SHIM_SIZE = 0x1f4,
    WORKER_SIZE = 0x1960,
    SRAM_END_INSN = 0x9f0,
    WRITE_BRANCH = 0xa3e,
    SKIP_LIMIT = 0xd800,
    KEEP_LIMIT = 0x46c0, // Thumb-1 NOP (mov r8,r8)

    STOCK_COUNT = 0x1c23, // movs r3, r4
    FIXED_END = 0x1913,   // adds r3, r2, r4
    PATTERNS = 0x4539c
};

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static unsigned get16(const uint8_t *p) { return p[0] | ((unsigned)p[1] << 8); }
static void set32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t payload_crc(const uint8_t *out, unsigned len)
{
    uint32_t crc = ~0u;
    for (unsigned i = 0; i < len; ++i) {
        crc ^= out[i];
        for (unsigned j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ ((0u - (crc & 1)) & 0xedb88320);
    }
    return ~crc;
}

static bool stock(FILE *f, long offset, uint8_t *out, unsigned len, uint32_t expected)
{
    if (fseek(f, 0x200 + offset, SEEK_SET) || fread(out, 1, len, f) != len)
        return false;
    return payload_crc(out, len) == expected;
}

// Verify the unchanging part of the stock worker independently of the
// backing addresses and geometry in its first sixteen bytes.
bool bank_verify_worker(void)
{
    FILE *f = fopen(BANK_OVERLAY, "rb");
    if (!f)
        return false;
    uint8_t *buf = malloc(WORKER_SIZE - 16);
    bool ok = buf && !fseek(f, 0x210, SEEK_SET) &&
              fread(buf, 1, WORKER_SIZE - 16, f) == WORKER_SIZE - 16;
    if (ok) {
        // Normalize only the known stock, read-only fix and bounded variants
        // in the temporary verification buffer. Reject a write-only patch.
        uint8_t *branch = buf + WRITE_BRANCH - 16;
        uint8_t *insn = buf + SRAM_END_INSN - 16;
        if (get16(insn) == FIXED_END) {
            if (get16(branch) == KEEP_LIMIT) {
                branch[0] = SKIP_LIMIT & 255;
                branch[1] = SKIP_LIMIT >> 8;
            }
            insn[0] = STOCK_COUNT & 255;
            insn[1] = STOCK_COUNT >> 8;
        }
        ok = get16(insn) == STOCK_COUNT &&
             payload_crc(buf, WORKER_SIZE - 16) == 0xa39b2feb;
    }
    free(buf);
    return fclose(f) == 0 && ok;
}

// Compare the known ARM startup sequence, ignoring the literal distance
// and branch displacement. The source data follows the autoload table.
static bool autoload(uint8_t *arm, unsigned n, const uint8_t *patterns, uint8_t **wram,
                     unsigned *length)
{
    for (unsigned at = 0; at + 40 <= n; at += 4) {
        if ((get32(arm + at) & 0xfffff000) != 0xe59f0000 ||
            memcmp(arm + at + 4, patterns + 4, 16) || arm[at + 23] != patterns[23] ||
            memcmp(arm + at + 24, patterns + 24, 16))
            continue;
        unsigned lit = at + 8 + (get32(arm + at) & 4095);
        if (lit + 4 > n || (lit & 3))
            continue;
        uint32_t d = get32(arm + lit) - ARM7_BASE;
        if (d > n - 12 || (d & 3))
            continue;
        unsigned first = get32(arm + d) - ARM7_BASE, end = get32(arm + d + 4) - ARM7_BASE;
        unsigned src = get32(arm + d + 8) - ARM7_BASE;
        if (first >= end || end > n || (end - first) % 12 || src > n || (src & 3))
            continue;
        for (unsigned t = first; t < end; t += 12) {
            unsigned dest = get32(arm + t), size = get32(arm + t + 4), zero = get32(arm + t + 8);
            if (size > n - src || (size & 3))
                return false;
            if (dest >= 0x02000000 && dest < 0x02800000 &&
                (dest > WORKER || size > WORKER - dest || zero > WORKER - dest - size))
                return false;
            if (dest == WRAM) {
                if (*wram || size < SHIM_SIZE || size > 0x18000)
                    return false;
                *wram = arm + src;
                *length = size;
            }
            src += size;
        }
        return *wram != NULL;
    }
    return false;
}

// Decode the five table families seen in the stock matcher.
static bool dispatch(const uint8_t *w, unsigned n, const uint8_t *sig, unsigned fn[13])
{
    for (unsigned family = 0; family < 5; ++family) {
        unsigned step = family >= 3 ? 2 : 4;
        for (unsigned at = 0; at + 56 <= n; at += step) {
            const uint8_t *p = w + at;
            unsigned table = at;
            switch (family) {
            case 0:
                if (get32(p + 52) != 64)
                    continue;
                break;
            case 1:
                if (p[3] != 0xeb || memcmp(p + 4, sig + (0x453f4 - PATTERNS) + 4, 4) ||
                    memcmp(p + 12, sig + (0x453f4 - PATTERNS) + 12, 16) ||
                    (get32(p + 28) & 0xfffff000) != 0xe59f1000 ||
                    memcmp(p + 32, sig + (0x453f4 - PATTERNS) + 32, 12))
                    continue;
                table = at + 36 + (get32(p + 28) & 4095);
                if (table > n - 4)
                    continue;
                table = get32(w + table) - WRAM;
                break;
            case 2:
                if (at + 68 > n || memcmp(p, sig + (0x45448 - PATTERNS), 12))
                    continue;
                table = at + 16;
                break;
            case 3:
                if (memcmp(p + 8, sig + (0x45428 - PATTERNS) + 8, 12) || p[21] != 0x49 ||
                    get16(p + 22) != 0x5889)
                    continue;
                table = ((at + 24) & ~3u) + p[20] * 4;
                if (table > n - 4)
                    continue;
                table = get32(w + table) - WRAM;
                break;
            default:
                if (memcmp(p, sig + (0x45494 - PATTERNS), 20))
                    continue;
                table = at + 20;
            }
            if (table > n - (family == 4 ? 26 : 52))
                continue;
            unsigned j = 0;
            for (; j < 13; ++j) {
                unsigned pos = table + 4 * j;
                if (family == 4)
                    fn[j] = table + get16(w + table + 2 * j);
                else if (family == 2) {
                    uint32_t op = get32(w + pos);
                    if (op >> 24 != 0xea)
                        break;
                    fn[j] = pos + 8 + ((int32_t)(op << 8) >> 6);
                } else
                    fn[j] = get32(w + pos) - WRAM;
                if (fn[j] >= n)
                    break;
            }
            if (j == 13)
                return true;
        }
    }
    return false;
}

// The verified AZEP WRAM uses direct ARM calls. Slot 10 shares the
// unsupported-operation handler. Keep it intact, just as stock does.
// Restrict this variant to the complete relocated WRAM image we replayed.
static bool direct_calls(uint8_t *w, unsigned n, const unsigned fn[13], unsigned *start)
{
    if (n != 0xf180 || fn[2] != 0xb1e4 || fn[10] != fn[5]) return false;
#ifdef XULU_BANK_CHECK
    if (payload_crc(w, n) != 0xdad79448u) return false;
#else
    if (payload_crc(w, n) != 0x98a76dbdu) return false;
#endif
    const unsigned slots[] = {2, 6, 7, 8, 9, 11, 12};
    const unsigned offsets[] = {0, 16, 16, 16, 16, 12, 0};
    const unsigned targets[] = {0xa94c, 0xa9ec, 0xab10, 0xaa58, 0xabc8, 0xac58, 0xacf4};
    const unsigned entries[] = {0, 0, 1, 1, 2, 4, 5};
    unsigned sites[7];
    *start = targets[0];
    for (unsigned j = 0; j < 7; ++j) {
        unsigned at = fn[slots[j]] + offsets[j];
        if ((at & 3) || at < *start + SHIM_SIZE || at > n - 4) return false;
        uint32_t call = get32(w + at);
        if ((call >> 24) != 0xeb ||
            at + 8 + ((int32_t)(call << 8) >> 6) != targets[j]) return false;
        sites[j] = at;
    }
    set32(w + sites[0], 0xe1a00000);
    for (unsigned j = 1; j < 7; ++j) {
        unsigned delta = *start + 8 * entries[j] - (sites[j] + 8);
        set32(w + sites[j], 0xeb000000 | ((delta >> 2) & 0xffffff));
    }
    return true;
}

// These ARM7 dispatchers use direct BL calls and a different table
// prologue. Validate the entire WRAM image and every destination first.
struct bank_call { uint16_t site, target; uint8_t entry; };
static bool title_calls(uint8_t *w, unsigned n, const uint8_t *code, unsigned *start,
                        bool *range_erase)
{
    const struct bank_call *calls;
    unsigned count;
    if (n == 0xf70c && (!memcmp(code, "ADAE", 4) || !memcmp(code, "APAE", 4))) {
#ifdef XULU_BANK_CHECK
        if (payload_crc(w,n) != 0x3882088du) return false;
#else
        if (payload_crc(w,n) != 0x602d91b8u) return false;
#endif
        static const struct bank_call diamond[] = {
            {0x8c18,0x845c,0}, {0x8c4c,0x83ec,0}, {0x8c64,0x8264,1},
            {0x8c7c,0x8328,1}, {0x8c94,0x81bc,2}, {0x8ca8,0x8128,4},
            {0x8cb0,0x80d0,5}
        };
        calls = diamond;
        count = sizeof(diamond)/sizeof(*diamond);
        *start = 0x80d0;
#ifndef XULU_BANK_CHECK
    } else if ((n == 0xf4b0 && (!memcmp(code,"YC2P",4) || !memcmp(code,"CDGE",4))) ||
               (n == 0xec94 && !memcmp(code,"CPUE",4)) ||
               (n == 0xeba4 && (!memcmp(code,"IPKE",4) || !memcmp(code,"IPGE",4)))) {
        // Three verified WRAM builds with the same relative save routines.
        // HG/SS moves the dispatcher four bytes further from the routines.
        const uint32_t crc = payload_crc(w,n);
        if (n == 0xf4b0 && crc == 0x9906dcf4u) *start = 0xaaac;
        else if (n == 0xec94 && crc == 0xb3cd7bc6u) *start = 0x7ba8;
        else if (n == 0xeba4 && crc == 0x24a40101u) *start = 0x7b98;
        else return false;
        static const struct bank_call relative[] = {
            {0x904,0,0}, {0x934,0x58,0}, {0x948,0x17c,1}, {0x95c,0xc4,1},
            {0x970,0x234,2}, {0x980,0x2c4,3}, {0x990,0x360,3}, {0x998,0x3fc,5}
        };
        calls = relative;
        count = sizeof(relative)/sizeof(*relative);
        *range_erase = true;
#endif
    } else return false;
    unsigned base = *range_erase ? *start : 0;
    unsigned dispatch_base = base + (base == 0x7b98 ? 4 : 0);
    for (unsigned i = 0; i < count; ++i) {
        unsigned at = dispatch_base + calls[i].site;
        uint32_t expected = 0xeb000000u | (((base + calls[i].target - at - 8u) >> 2) & 0xffffff);
        if (at < *start + SHIM_SIZE || at > n-4 || get32(w+at) != expected) return false;
    }
    set32(w + dispatch_base + calls[0].site, 0xe1a00000);
    for (unsigned i = 1; i < count; ++i) {
        unsigned at = dispatch_base + calls[i].site;
        // The range-erase variants already call the verification site.
        if (*range_erase && calls[i].entry == 2) continue;
        unsigned destination = *start + 8*calls[i].entry;
        if (*range_erase && calls[i].entry == 1) destination = base + 0x2c4;
#ifndef XULU_BANK_CHECK
        // Diamond/Pearl load arguments via r9, with no descriptor in r3.
        if (!*range_erase && calls[i].entry == 1) destination = *start + 0x1fc;
        if (!*range_erase && calls[i].entry == 2) destination = *start + 0x1f4;
#endif
        unsigned delta = destination - at - 8;
        set32(w + at, 0xeb000000u | ((delta >> 2) & 0xffffff));
    }
    return true;
}

// Only accept recognized literal-load or Thumb BL wrappers with a known
// end instruction. Never guess a missing save handler's destination.
static bool redirect(uint8_t *w, unsigned n, const uint8_t *sig, const uint8_t *shim, const uint8_t *code)
{
    unsigned fn[13], site[13] = {0}, target[13] = {0};
    const unsigned arm[] = {0,       0,       0x45534, 0,       0,       0,      0x455c4,
                            0x455c4, 0x455c4, 0x455c4, 0x45630, 0x45630, 0x45534};
    const unsigned thumb[] = {0,       0,       0x45584, 0,       0,       0,      0x45604,
                              0x45604, 0x45604, 0x45604, 0x45698, 0x45698, 0x45584};
    const unsigned entry[] = {0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 3, 4, 5};
    unsigned start;
    bool range_erase = false;
    bool checked_title = title_calls(w, n, code, &start, &range_erase);
    if (checked_title) goto install;
    if (!dispatch(w, n, sig, fn))
        return false;
    if (direct_calls(w, n, fn, &start)) goto install;
    for (unsigned i = 2; i <= 12; i++) {
        if (!arm[i])
            continue;
        bool t = fn[i] & 1;
        unsigned at = fn[i] & ~1u;
        const uint8_t *pat = sig + ((t ? thumb[i] : arm[i]) - PATTERNS);
        unsigned len = get32(pat + 4);
        if (at > n - len)
            return false;
        if (t) {
            unsigned branch = at + len - 6;
            uint32_t hi = get16(w + branch), lo = get16(w + branch + 2);
            if (memcmp(w + at, pat + 8, len - 6) || (hi & 0xf800) != 0xf000 ||
                (lo & 0xf800) != 0xf800)
                return false;
            site[i] = branch;
            target[i] = branch + 4 + ((int32_t)(hi << 21) >> 9) + ((lo & 2047) << 1);
        } else {
            unsigned ins = at + len - 8;
            uint32_t ldr = get32(w + ins);
            if (memcmp(w + at, pat + 8, len - 8) || (ldr & 0xfffff000) != 0xe59fc000 ||
                get32(w + ins + 4) != 0xe12fff1c)
                return false;
            site[i] = i == 2 ? ins : ins + 8 + (ldr & 4095);
            unsigned literal = ins + 8 + (ldr & 4095);
            if (literal > n - 4 || (literal & 3))
                return false;
            target[i] = get32(w + literal) - WRAM;
        }
        if (target[i] >= n)
            return false;
    }
    start = (target[2] + 3) & ~3u;
    unsigned end = target[12] & ~1u;
    if (end < start || end > n - 4 || end - start < SHIM_SIZE)
        return false;
    unsigned stride = (fn[12] & 1) ? 2 : 4;
    while (end <= n - stride &&
           (stride == 2 ? get16(w + end) != 0x4770 : get32(w + end) != 0xe12fff1e))
        end += stride;
    if (end > n - stride)
        return false;
    for (unsigned i = 2; i <= 12; i++) {
        if (!arm[i])
            continue;
        if (target[i] < start || target[i] > end + 1 ||
            (site[i] < start + SHIM_SIZE && site[i] + 4 > start))
            return false;
        if (fn[i] & 1) {
            int delta = (int)(start + 48 + 10 * entry[i]) - (int)(site[i] + 4);
            uint32_t op =
                0xf000 | ((delta >> 12) & 2047) | ((0xf800u | ((delta >> 1) & 2047)) << 16);
            set32(w + site[i], i == 2 ? 0x46c046c0 : op);
        } else
            set32(w + site[i], i == 2 ? 0xe12fff1e : WRAM + start + 8 * entry[i]);
    }
install:
    memcpy(w + start, shim, SHIM_SIZE);
    // The range-erase variants send block and sector erase as (address, byte count).
    // Forward the preserved r1 to the worker as r2 before zeroing r1.
    if (range_erase) {
        if (get32(shim + 0x188) != 0x320122ffu) return false;
        set32(w + start + 0x188, 0x46c01c0au);
    }
#ifndef XULU_BANK_CHECK
    if (checked_title) {
        if (!range_erase) {
            // Adapter lives between the end of the shim and the verifier.
            // Branch displacements are in words from current PC + 8.
            set32(w+start+0x1f4, 0xe5993000u); // ldr r3,[r9]
            set32(w+start+0x1f8, 0xea00000du); // b +0x234
            set32(w+start+0x1fc, 0xe5993000u);
            set32(w+start+0x200, 0xea00002fu); // b +0x2c4
        }
        static const uint32_t verify[] = {
#include "city-verify.inc"
        };
        memcpy(w + start + 0x234, verify, sizeof(verify));
    }
#endif
    set32(w + start + 0x98, 0x200);
    set32(w + start + 0x9c, 0);
    set32(w + start + 0xa0, WORKER);
    set32(w + start + 0xa4, 0x2000);
    return true;
}


#ifndef XULU_BANK_CHECK
// Compact SDK5 (VDEE rev 0), DS mode only. The Thumb data handlers end
// exactly at the status writer. Keep the SDK initialization and locks.
static uint32_t compact_bl(unsigned from,unsigned to)
{
    unsigned d=to-from-4;
    return 0xf000u | ((d>>12)&2047) | ((0xf800u | ((d>>1)&2047))<<16);
}

static bool compact_save(uint8_t *arm,unsigned n,const uint8_t *shim)
{
    enum { READ=0xbd48 };
    static const uint8_t adapter[]={
#include "compact-save.inc"
    };
    static const uint16_t calls[][3]={
        {0xc1d4,0xbd48,0x30}, {0xc1e2,0xbe0c,0x210}, {0xc1f0,0xbd8c,0x210},
        {0xc1fe,0xbe8c,0x248}, {0xc20a,0xbee8,0x1f4}, {0xc216,0xbf48,0x1f8},
        {0xc21c,0xbfa8,0x62}
    };
    _Static_assert(READ+SHIM_SIZE+sizeof(adapter)+20==0xbfe8,"status overlap");
    if (n!=0x22b40 || payload_crc(arm,n)!=0x429733c8u ||
        get32(arm+0x5dc)!=ARM7_BASE+0x644 || get32(arm+n-32)!=WRAM ||
        get32(arm+n-28)!=0xd9d4 || get32(shim+0x188)!=0x320122ffu) return false;
    uint8_t *w=arm+0x644;
    for(unsigned i=0;i<sizeof calls/sizeof *calls;i++)
        if(get32(w+calls[i][0])!=compact_bl(calls[i][0],calls[i][1]))return false;
    uint8_t *dst=w+READ;
    memcpy(dst,shim,SHIM_SIZE);
    memcpy(dst+SHIM_SIZE,adapter,sizeof adapter);
    set32(dst+0x188,0x46c01c0au);
    set32(dst+0x98,0x200);
    set32(dst+0x9c,0);
    set32(dst+0xa0,WORKER);
    set32(dst+0xa4,0x2000);
    for(unsigned i=0;i<sizeof calls/sizeof *calls;i++)
        set32(w+calls[i][0],compact_bl(calls[i][0],READ+calls[i][2]));
    return true;
}

// SDK5 DS and DSi modes share the same validated dispatcher.
static bool patch_sdk5_ds(uint8_t *arm,const struct sdk5_layout *layout,const uint8_t *shim)
{
    unsigned n=layout->length;
    const uint8_t *meta=arm+layout->startup_shift;
    if (get32(meta+0x5d4)!=ARM7_BASE+n-32 || get32(meta+0x5d8)!=ARM7_BASE+n ||
        get32(meta+0x5dc)!=ARM7_BASE+0x644u+layout->startup_shift || get32(arm+n-32)!=WRAM ||
        get32(arm+n-28)!=layout->wram || get32(shim+0x188)!=0x320122ffu)
        return false;
    uint8_t *w=arm+0x644+layout->startup_shift;
    for (unsigned i=0;i<sizeof sdk5_calls/sizeof sdk5_calls[0];++i)
        if (get32(w+layout->dispatch+sdk5_calls[i].site)!=sdk5_call_word(layout,i,false))
            return false;
    // The standard SDK5 dispatcher uses [r5], earlier variants use [r4]. Range erases use
    // separate 64 KiB and 4 KiB alignment checks. See tests/sdk5-direct.py.
    static const uint32_t adapter[] = {
        0xe5953000u,0xea00000du,0xe5953000u,0xea00002fu,
        0xe3a02801u,0xea000000u,0xe3a02a01u,0xe2422001u,
        0xe180c001u,0xe11c0002u,0x0affff7du,0xe5953000u,
        0xe3a02002u,0xe5832000u,0xe12fff1eu,0
    };
    static const uint32_t verify[] = {
#include "city-verify.inc"
    };
    _Static_assert(SHIM_SIZE + sizeof(adapter) == 0x234, "SDK5 adapter layout");
    _Static_assert(0x234+sizeof(verify)+192 <= 0x3f8, "SDK5 scratch overlap");
    uint8_t *dst=w+layout->read;
    memcpy(dst,shim,SHIM_SIZE);
    set32(dst+0x188,0x46c01c0au);
    set32(dst+0x98,0x200);
    set32(dst+0x9c,0);
    set32(dst+0xa0,WORKER);
    set32(dst+0xa4,0x2000);
    memcpy(dst+SHIM_SIZE,adapter,sizeof(adapter));
    if (layout->descriptor_r4) {
        set32(dst+0x1f4,0xe5943000u);
        set32(dst+0x1fc,0xe5943000u);
        set32(dst+0x220,0xe5943000u);
    }
    memcpy(dst+0x234,verify,sizeof(verify));
    // Limit verification chunks to the 192 bytes before the status code.
    set32(dst+0x254,0xe35600c0u);
    set32(dst+0x258,0x83a090c0u);
    for (unsigned i=0;i<sizeof sdk5_calls/sizeof sdk5_calls[0];++i)
        set32(w+layout->dispatch+sdk5_calls[i].site,sdk5_call_word(layout,i,true));
    return true;
}
#endif

enum bank_patch_result bank_try_patch(uint8_t image[BANK_BYTES], const struct bank_pair *pair)
{
    uint32_t offset = get32(image + 0x30), n = get32(image + 0x3c);
    unsigned within = offset % BANK_CHUNK;
    if (get32(image + 0x7c) == 0x55aa9988 || get32(image + 0x20) < BANK_CHUNK ||
        get32(image + 0x34) != ARM7_BASE || get32(image + 0x38) != ARM7_BASE ||
        get32(image + 0x7c) == 0x12345678 || offset < BANK_CHUNK || offset % 4 || n < SHIM_SIZE ||
        n > 0x3c000 - within)
        return BANK_PATCH_ERROR;
    uint8_t *arm = image + BANK_CHUNK + within, *w = NULL;
    unsigned length = 0;
    uint8_t *resources = malloc(0x314 + SHIM_SIZE);
    if (!resources)
        return BANK_PATCH_ERROR;
#if defined(XULU_MENU) || defined(XULU_STANDALONE_TWL)
    // Prefer the preserved original. For a side-by-side test the root
    // may still contain stock XMenu. Both paths require all three CRCs.
    FILE *f = fopen("fat:/DSYSTEM/XMENU.BAK", "rb");
    if (!f && errno==ENOENT) f=fopen("fat:/xmenu.dat","rb");
#else
    FILE *f = fopen("fat:/xmenu.dat", "rb");
#endif
    bool ok = f && stock(f, PATTERNS, resources, 0x314, 0x39f3fd0c) &&
              stock(f, 0x88c50, resources + 0x314, SHIM_SIZE, 0xa6926f0e) &&
              stock(f, 0x88fd8, image + 0x200, WORKER_SIZE, 0x8c36de51);
    if (f && fclose(f))
        ok = false;
    if (!ok)
#if defined(XULU_MENU) || defined(XULU_STANDALONE_TWL)
        puts("Need stock DSYSTEM/XMENU.BAK.");
#else
        puts("Need stock xmenu.dat.");
#endif
    if (ok) {
        // Only the stock reference checker models XMenu's IRQ forwarder.
        // Our loader needs the game's native interrupt vector.
#ifdef XULU_BANK_CHECK
        for (unsigned i = 0; i + 4 <= n; i += 4)
            if (get32(arm + i) == 0x0380fffc)
                set32(arm + i, 0x027fca48);
#endif
#ifndef XULU_BANK_CHECK
        const struct sdk5_layout *layout=(image[18]==2 || image[18]==3)
            ? sdk5_layout_for(arm,n) : NULL;
        if (!memcmp(image+12,"VDEE",4)) {
            ok=image[18]==2 && !image[30] && !image[0x96] && !image[0x97] &&
                payload_crc(image,512)==0x53d98661u && compact_save(arm,n,resources+0x314);
            // This dispatcher cannot fall back to an unpatched 4 Mbit launch.
            if (!ok) { free(resources); return BANK_PATCH_ERROR; }
        } else if (layout) {
            ok = patch_sdk5_ds(arm,layout,resources+0x314);
        } else
#endif
        {
            ok = autoload(arm,n,resources,&w,&length) &&
                 redirect(w,length,resources,resources+0x314,image+12);
        }
        if (!ok) {
            free(resources);
            return BANK_PATCH_MISS;
        }
    }
    free(resources);
    if (!ok)
        return BANK_PATCH_ERROR;
#ifndef XULU_BANK_CHECK
    // The verified XMenu worker uses a page-relative start and exclusive
    // end. Its final chunk passes a count instead. Correct the copy only.
    uint8_t *insn = image + 0x200 + SRAM_END_INSN;
    if (get16(insn) != STOCK_COUNT) return BANK_PATCH_ERROR;
    insn[0] = FIXED_END & 255;
    insn[1] = FIXED_END >> 8;
    // R4 already holds min(remaining, 128 - (offset & 127)).
    // A BHI after CMP r5,#128 bypasses MOV r2,r4 for long writes.
    // Always use that bounded length, matching the source/address advance.
    uint8_t *branch = image + 0x200 + WRITE_BRANCH;
    if (get16(branch-2)!=0x2d80 || get16(branch)!=SKIP_LIMIT ||
        get16(branch+2)!=0x1c22) return BANK_PATCH_ERROR;
    branch[0] = KEEP_LIMIT & 255;
    branch[1] = KEEP_LIMIT >> 8;
#endif
    set32(image + 0x204, pair->addr[0]);
    set32(image + 0x208, pair->addr[1]);
    set32(image + 0x20c, pair->pages);
    return BANK_PATCH_READY;
}

bool bank_patch(uint8_t image[BANK_BYTES], const struct bank_pair *pair)
{
    return bank_try_patch(image, pair) == BANK_PATCH_READY;
}
