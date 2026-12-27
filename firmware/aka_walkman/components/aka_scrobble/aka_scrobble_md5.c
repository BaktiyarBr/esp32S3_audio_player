#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "aka_scrobble_md5.h"

#define BLOCK_BYTES 64
#define LENGTH_BYTES 8
#define DIGEST_WORDS 4

static const uint8_t SHIFTS[] = {7, 12, 17, 22, 5, 9,  14, 20,
                                 4, 11, 16, 23, 6, 10, 15, 21};

// floor(abs(sin(i + 1)) * 2^32), from the RFC.
static const uint32_t SINES[BLOCK_BYTES] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613,
    0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193,
    0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d,
    0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
    0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122,
    0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244,
    0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
    0xeb86d391,
};

static uint32_t rotate(uint32_t value, unsigned bits)
{
    return (value << bits) | (value >> (32 - bits));
}

static void mix(uint32_t state[DIGEST_WORDS], const uint8_t block[BLOCK_BYTES])
{
    uint32_t words[16];
    for (int i = 0; i < 16; i++) {
        words[i] = (uint32_t)block[i * 4] | (uint32_t)block[i * 4 + 1] << 8
                   | (uint32_t)block[i * 4 + 2] << 16 | (uint32_t)block[i * 4 + 3] << 24;
    }
    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    for (int i = 0; i < BLOCK_BYTES; i++) {
        uint32_t f = 0;
        int word = 0;
        if (i < 16) {
            f = (b & c) | (~b & d);
            word = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            word = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            word = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            word = (7 * i) % 16;
        }
        const uint32_t next = b + rotate(a + f + SINES[i] + words[word],
                                         SHIFTS[i / 16 * 4 + i % 4]);
        a = d;
        d = c;
        c = b;
        b = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void aka_scrobble_md5_hex(const void *data, size_t length,
                          char hex[AKA_SCROBBLE_MD5_HEX_BYTES])
{
    uint32_t state[DIGEST_WORDS] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    const uint8_t *bytes = data;
    size_t left = length;
    for (; left >= BLOCK_BYTES; left -= BLOCK_BYTES, bytes += BLOCK_BYTES) {
        mix(state, bytes);
    }
    // The end: a 1 bit, zeros, and the length in bits, in one block or two.
    uint8_t tail[2 * BLOCK_BYTES] = {0};
    memcpy(tail, bytes, left);
    tail[left] = 0x80;
    const size_t blocks = left + 1 + LENGTH_BYTES <= BLOCK_BYTES ? 1 : 2;
    const uint64_t bits = (uint64_t)length * 8;
    for (int i = 0; i < LENGTH_BYTES; i++) {
        tail[blocks * BLOCK_BYTES - LENGTH_BYTES + i] = (uint8_t)(bits >> (8 * i));
    }
    for (size_t i = 0; i < blocks; i++) {
        mix(state, tail + i * BLOCK_BYTES);
    }
    for (int i = 0; i < DIGEST_WORDS * 4; i++) {
        snprintf(hex + 2 * i, 3, "%02x", (unsigned)(state[i / 4] >> (8 * (i % 4))) & 0xffu);
    }
}
