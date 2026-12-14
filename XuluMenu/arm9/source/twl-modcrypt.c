#include "twl-modcrypt.h"

#include <string.h>

static uint32_t load32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint8_t xtime(uint8_t a)
{
    return (a << 1) ^ ((a & 0x80) ? 0x1b : 0);
}

static uint8_t multiply(uint8_t a, uint8_t b)
{
    uint8_t result = 0;
    while (b) {
        if (b & 1) result ^= a;
        a = xtime(a);
        b >>= 1;
    }
    return result;
}

static uint8_t rol8(uint8_t value, unsigned bits)
{
    return (value << bits) | (value >> (8 - bits));
}

static void aes128_init(struct xulu_twl_modcrypt *crypto, const uint8_t key[16])
{
    // Generate the FIPS 197 substitution table once per key.
    for (unsigned i = 0; i < 256; ++i) {
        uint8_t inverse = 0;
        if (i) {
            uint8_t power = i;
            inverse = 1;
            for (unsigned exponent = 254; exponent; exponent >>= 1) {
                if (exponent & 1) inverse = multiply(inverse, power);
                power = multiply(power, power);
            }
        }
        crypto->sbox[i] = inverse ^ rol8(inverse, 1) ^ rol8(inverse, 2) ^
                         rol8(inverse, 3) ^ rol8(inverse, 4) ^ 0x63;
    }

    uint8_t *round_key = crypto->round_key;
    for (unsigned i = 0; i < 16; ++i) round_key[i] = key[15 - i];
    uint8_t rcon = 1;
    for (unsigned i = 16; i < 176; i += 4) {
        uint8_t word[4];
        memcpy(word, round_key + i - 4, sizeof(word));
        if (!(i % 16)) {
            uint8_t first = word[0];
            for (unsigned j = 0; j < 3; ++j) word[j] = crypto->sbox[word[j + 1]];
            word[3] = crypto->sbox[first];
            word[0] ^= rcon;
            rcon = xtime(rcon);
        }
        for (unsigned j = 0; j < 4; ++j)
            round_key[i + j] = round_key[i - 16 + j] ^ word[j];
    }
}

static void aes128_encrypt(const struct xulu_twl_modcrypt *crypto, uint8_t block[16])
{
    for (unsigned i = 0; i < 16; ++i) block[i] ^= crypto->round_key[i];
    for (unsigned round = 1; round <= 10; ++round) {
        uint8_t shifted[16];
        for (unsigned col = 0; col < 4; ++col)
            for (unsigned row = 0; row < 4; ++row)
                shifted[col * 4 + row] = crypto->sbox[block[((col + row) & 3) * 4 + row]];
        if (round != 10) {
            for (unsigned col = 0; col < 4; ++col) {
                uint8_t *p = shifted + col * 4;
                const uint8_t first = p[0];
                const uint8_t sum = p[0] ^ p[1] ^ p[2] ^ p[3];
                for (unsigned row = 0; row < 3; ++row)
                    p[row] ^= sum ^ xtime(p[row] ^ p[row + 1]);
                p[3] ^= sum ^ xtime(p[3] ^ first);
            }
        }
        for (unsigned i = 0; i < 16; ++i)
            block[i] = shifted[i] ^ crypto->round_key[round * 16 + i];
    }
}

static void modcrypt_key(const uint8_t *h, uint8_t key[16])
{
    if ((h[0x1c] & 4) || (h[0x1bf] & 0x80)) {
        memcpy(key, h, 16);
        return;
    }
    // The DSi ROM key uses the game code and the ARM9i hash in the header.
    static const uint8_t scrambler[16] = {
        0x79, 0x3e, 0x4f, 0x1a, 0x5f, 0x0f, 0x68, 0x2a,
        0x58, 0x02, 0x59, 0x29, 0x4e, 0xfb, 0xfe, 0xff
    };
    uint8_t mixed[16] = "Nintendo";
    for (unsigned i = 0; i < 4; ++i)
        mixed[8 + i] = mixed[15 - i] = h[0x0c + i];
    unsigned carry = 0;
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned sum = (mixed[i] ^ h[0x350 + i]) + scrambler[i] + carry;
        mixed[i] = sum;
        carry = sum >> 8;
    }
    // Rotate the little-endian 128-bit word left by 42 bits.
    for (unsigned i = 0; i < 16; ++i)
        key[i] = (mixed[(i + 11) & 15] << 2) | (mixed[(i + 10) & 15] >> 6);
}

bool xulu_twl_modcrypt_init(struct xulu_twl_modcrypt *crypto,
                            const uint8_t header[XULU_TWL_HEADER_BYTES], uint32_t rom_size)
{
    memset(crypto->ranges, 0, sizeof(crypto->ranges));
    if (!(header[0x1c] & 2)) return true;
    static const unsigned counters[] = {0x300, 0x314};
    for (unsigned i = 0; i < 2; ++i) {
        struct xulu_twl_crypto_range *range = &crypto->ranges[i];
        range->start = load32(header + 0x220 + 8 * i);
        range->length = load32(header + 0x224 + 8 * i);
        if (!range->length) continue;
        if (range->start < XULU_TWL_HEADER_BYTES || range->start >= rom_size ||
            range->length > rom_size - range->start) return false;
        memcpy(range->counter, header + counters[i], 16);
    }
    const struct xulu_twl_crypto_range *a = &crypto->ranges[0], *b = &crypto->ranges[1];
    if (a->length && b->length && a->start < b->start + b->length &&
        b->start < a->start + a->length) return false;

    uint8_t key[16];
    modcrypt_key(header, key);
    aes128_init(crypto, key);
    return true;
}

static void transform(const struct xulu_twl_modcrypt *crypto, const uint8_t counter[16],
                      uint32_t offset, uint8_t *data, size_t length)
{
    uint8_t ctr[16];
    uint32_t carry = offset / 16;
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned sum = counter[i] + (carry & 255);
        ctr[15 - i] = sum;
        carry = (carry >> 8) + (sum >> 8);
    }
    unsigned skip = offset % 16;
    while (length) {
        uint8_t stream[16];
        memcpy(stream, ctr, 16);
        aes128_encrypt(crypto, stream);
        const unsigned count = length < 16 - skip ? length : 16 - skip;
        for (unsigned i = 0; i < count; ++i) data[i] ^= stream[15 - skip - i];
        data += count;
        length -= count;
        skip = 0;
        for (unsigned i = 16; i && !++ctr[i - 1]; --i) {}
    }
}

bool xulu_twl_modcrypt_apply(const struct xulu_twl_modcrypt *crypto, uint32_t offset,
                             uint8_t *data, size_t length)
{
    bool applied = false;
    for (unsigned i = 0; i < 2; ++i) {
        const struct xulu_twl_crypto_range *range = &crypto->ranges[i];
        if (!range->length) continue;
        const uint32_t first = offset > range->start ? offset : range->start;
        const uint64_t file_end = (uint64_t)offset + length;
        const uint32_t region_end = range->start + range->length;
        const uint32_t last = file_end < region_end ? file_end : region_end;
        if (first >= last) continue;
        transform(crypto, range->counter, first - range->start, data + (first - offset), last - first);
        applied = true;
    }
    return applied;
}
