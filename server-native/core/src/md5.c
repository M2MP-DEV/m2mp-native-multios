/* SPDX-License-Identifier: MIT */
#include "m2native/md5.h"

#include <string.h>

static const uint32_t K[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
    0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
    0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
    0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
    0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};

static const unsigned char SHIFT[4][4] = {
    {7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21},
};

static uint32_t rol(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }

static void process_block(uint32_t state[4], const unsigned char *p)
{
    uint32_t w[16];
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    int i;

    for (i = 0; i < 16; ++i)
        w[i] = (uint32_t) p[i * 4] | ((uint32_t) p[i * 4 + 1] << 8) | ((uint32_t) p[i * 4 + 2] << 16)
               | ((uint32_t) p[i * 4 + 3] << 24);

    for (i = 0; i < 64; ++i) {
        uint32_t f;
        unsigned g;
        int round = i >> 4;

        switch (round) {
        case 0: f = (b & c) | (~b & d); g = (unsigned) i; break;
        case 1: f = (d & b) | (~d & c); g = (unsigned) (5 * i + 1) & 15; break;
        case 2: f = b ^ c ^ d; g = (unsigned) (3 * i + 5) & 15; break;
        default: f = c ^ (b | ~d); g = (unsigned) (7 * i) & 15; break;
        }
        f += a + K[i] + w[g];
        a = d;
        d = c;
        c = b;
        b += rol(f, SHIFT[round][i & 3]);
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void m2_md5_init(m2_md5_ctx *c)
{
    c->state[0] = 0x67452301u;
    c->state[1] = 0xefcdab89u;
    c->state[2] = 0x98badcfeu;
    c->state[3] = 0x10325476u;
    c->bits[0] = c->bits[1] = 0;
}

void m2_md5_update(m2_md5_ctx *c, const void *data, size_t len)
{
    const unsigned char *in = (const unsigned char *) data;
    size_t used = (c->bits[0] >> 3) & 63;
    uint32_t add = (uint32_t) (len << 3);

    if ((c->bits[0] += add) < add)
        c->bits[1]++;
    c->bits[1] += (uint32_t) ((uint64_t) len >> 29);

    if (used) {
        size_t room = 64 - used;

        if (len < room) {
            memcpy(c->block + used, in, len);
            return;
        }
        memcpy(c->block + used, in, room);
        process_block(c->state, c->block);
        in += room;
        len -= room;
    }
    while (len >= 64) {
        process_block(c->state, in);
        in += 64;
        len -= 64;
    }
    memcpy(c->block, in, len);
}

void m2_md5_final(unsigned char digest[M2_MD5_DIGEST_SIZE], m2_md5_ctx *c)
{
    static const unsigned char pad[64] = {0x80};
    unsigned char length[8];
    size_t used = (c->bits[0] >> 3) & 63;
    int i;

    for (i = 0; i < 4; ++i) {
        length[i] = (unsigned char) (c->bits[0] >> (8 * i));
        length[4 + i] = (unsigned char) (c->bits[1] >> (8 * i));
    }
    m2_md5_update(c, pad, used < 56 ? 56 - used : 120 - used);
    m2_md5_update(c, length, 8);
    for (i = 0; i < 16; ++i)
        digest[i] = (unsigned char) (c->state[i >> 2] >> (8 * (i & 3)));
    memset(c, 0, sizeof(*c));
}

void m2_md5_hex(const void *data, size_t len, char out[33])
{
    static const char digits[] = "0123456789abcdef";
    m2_md5_ctx c;
    unsigned char d[M2_MD5_DIGEST_SIZE];
    int i;

    m2_md5_init(&c);
    m2_md5_update(&c, data, len);
    m2_md5_final(d, &c);
    for (i = 0; i < 16; ++i) {
        out[i * 2] = digits[d[i] >> 4];
        out[i * 2 + 1] = digits[d[i] & 15];
    }
    out[32] = '\0';
}
