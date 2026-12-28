// Byte by byte throughout: the control connection carries a few kilobytes.
#include <string.h>

#include "aka_sp_shannon.h"

#define N AKA_SP_SHANNON_WORDS
#define INITIAL_KONST 0x6996c53au
#define KEY_WORD 13 // the register word that key and MAC input go into

static uint32_t rotl(uint32_t value, unsigned bits)
{
    return (value << bits) | (value >> (32 - bits));
}

static uint32_t sbox1(uint32_t w)
{
    w ^= rotl(w, 5) | rotl(w, 7);
    w ^= rotl(w, 19) | rotl(w, 22);
    return w;
}

static uint32_t sbox2(uint32_t w)
{
    w ^= rotl(w, 7) | rotl(w, 22);
    w ^= rotl(w, 5) | rotl(w, 19);
    return w;
}

static void cycle(aka_sp_shannon_t *s)
{
    uint32_t t = s->r[12] ^ s->r[13] ^ s->konst;
    t = sbox1(t) ^ rotl(s->r[0], 1);
    memmove(&s->r[0], &s->r[1], (N - 1) * sizeof(s->r[0]));
    s->r[N - 1] = t;
    t = sbox2(s->r[2] ^ s->r[15]);
    s->r[0] ^= t;
    s->stream_word = t ^ s->r[8] ^ s->r[12];
}

static void mac_input(aka_sp_shannon_t *s, uint32_t word)
{
    const uint32_t t = s->crc[0] ^ s->crc[2] ^ s->crc[15] ^ word;
    memmove(&s->crc[0], &s->crc[1], (N - 1) * sizeof(s->crc[0]));
    s->crc[N - 1] = t;
    s->r[KEY_WORD] ^= word;
}

static void diffuse(aka_sp_shannon_t *s)
{
    for (int i = 0; i < N; i++) {
        cycle(s);
    }
}

static void add_word(aka_sp_shannon_t *s, uint32_t word)
{
    s->r[KEY_WORD] ^= word;
    cycle(s);
}

// Key or nonce: words least significant byte first, the last one padded with
// zeroes, then the length.
static void load(aka_sp_shannon_t *s, const uint8_t *data, size_t len)
{
    for (size_t at = 0; at < len; at += 4) {
        uint32_t word = 0;
        for (size_t i = 0; i < 4 && at + i < len; i++) {
            word |= (uint32_t)data[at + i] << (8 * i);
        }
        add_word(s, word);
    }
    add_word(s, (uint32_t)len);
    memcpy(s->crc, s->r, sizeof(s->crc));
    diffuse(s);
    // Loading cannot be run backwards.
    for (int i = 0; i < N; i++) {
        s->r[i] ^= s->crc[i];
    }
}

void aka_sp_shannon_key(aka_sp_shannon_t *s, const uint8_t *key, size_t len)
{
    memset(s, 0, sizeof(*s));
    s->r[0] = 1;
    s->r[1] = 1;
    for (int i = 2; i < N; i++) {
        s->r[i] = s->r[i - 1] + s->r[i - 2];
    }
    s->konst = INITIAL_KONST;
    load(s, key, len);
    s->konst = s->r[0];
    memcpy(s->keyed, s->r, sizeof(s->keyed));
    s->bits_left = 0;
}

void aka_sp_shannon_nonce(aka_sp_shannon_t *s, uint32_t number)
{
    const uint8_t nonce[4] = {(uint8_t)(number >> 24), (uint8_t)(number >> 16),
                              (uint8_t)(number >> 8), (uint8_t)number};
    memcpy(s->r, s->keyed, sizeof(s->r));
    s->konst = INITIAL_KONST;
    load(s, nonce, sizeof(nonce));
    s->konst = s->r[0];
    s->bits_left = 0;
}

// The MAC is taken over the plain bytes, so which side of the XOR goes into it
// depends on the direction.
static void crypt(aka_sp_shannon_t *s, uint8_t *data, size_t len, int decrypt)
{
    for (size_t i = 0; i < len; i++) {
        if (s->bits_left == 0) {
            cycle(s);
            s->mac_word = 0;
            s->bits_left = 32;
        }
        const int shift = 32 - s->bits_left;
        const uint8_t in = data[i];
        const uint8_t out = in ^ (uint8_t)(s->stream_word >> shift);
        s->mac_word ^= (uint32_t)(decrypt ? out : in) << shift;
        data[i] = out;
        s->bits_left -= 8;
        if (s->bits_left == 0) {
            mac_input(s, s->mac_word);
        }
    }
}

void aka_sp_shannon_encrypt(aka_sp_shannon_t *s, uint8_t *data, size_t len)
{
    crypt(s, data, len, 0);
}

void aka_sp_shannon_decrypt(aka_sp_shannon_t *s, uint8_t *data, size_t len)
{
    crypt(s, data, len, 1);
}

void aka_sp_shannon_finish(aka_sp_shannon_t *s, uint8_t mac[AKA_SP_SHANNON_MAC_BYTES])
{
    if (s->bits_left != 0) {
        mac_input(s, s->mac_word);
    }
    // Only the register is marked, not the CRC: no plain text can do this.
    cycle(s);
    s->r[KEY_WORD] ^= INITIAL_KONST ^ ((uint32_t)s->bits_left << 3);
    s->bits_left = 0;
    for (int i = 0; i < N; i++) {
        s->r[i] ^= s->crc[i];
    }
    diffuse(s);
    cycle(s);
    for (int i = 0; i < AKA_SP_SHANNON_MAC_BYTES; i++) {
        mac[i] = (uint8_t)(s->stream_word >> (8 * i));
    }
}
