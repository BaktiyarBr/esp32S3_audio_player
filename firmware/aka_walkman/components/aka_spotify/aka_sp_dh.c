// Montgomery multiplication over 32-bit words. The exponentiation does the same
// work for every bit of the secret.
#include <string.h>

#include "aka_sp_dh.h"

#define WORDS (AKA_SP_DH_BYTES / 4)
#define BITS (AKA_SP_DH_BYTES * 8)

typedef struct {
    uint32_t w[WORDS]; // least significant first
} num_t;

// RFC 2409, 6.1, most significant byte first.
static const uint8_t PRIME[AKA_SP_DH_BYTES] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc9, 0x0f, 0xda, 0xa2,
    0x21, 0x68, 0xc2, 0x34, 0xc4, 0xc6, 0x62, 0x8b, 0x80, 0xdc, 0x1c, 0xd1,
    0x29, 0x02, 0x4e, 0x08, 0x8a, 0x67, 0xcc, 0x74, 0x02, 0x0b, 0xbe, 0xa6,
    0x3b, 0x13, 0x9b, 0x22, 0x51, 0x4a, 0x08, 0x79, 0x8e, 0x34, 0x04, 0xdd,
    0xef, 0x95, 0x19, 0xb3, 0xcd, 0x3a, 0x43, 0x1b, 0x30, 0x2b, 0x0a, 0x6d,
    0xf2, 0x5f, 0x14, 0x37, 0x4f, 0xe1, 0x35, 0x6d, 0x6d, 0x51, 0xc2, 0x45,
    0xe4, 0x85, 0xb5, 0x76, 0x62, 0x5e, 0x7e, 0xc6, 0xf4, 0x4c, 0x42, 0xe9,
    0xa6, 0x3a, 0x36, 0x20, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
};

static num_t from_bytes(const uint8_t *bytes, size_t len)
{
    num_t out = {0};
    for (size_t i = 0; i < len; i++) {
        out.w[i / 4] |= (uint32_t)bytes[len - 1 - i] << (8 * (i % 4));
    }
    return out;
}

static void to_bytes(const num_t *value, uint8_t out[AKA_SP_DH_BYTES])
{
    for (size_t i = 0; i < AKA_SP_DH_BYTES; i++) {
        out[AKA_SP_DH_BYTES - 1 - i] = (uint8_t)(value->w[i / 4] >> (8 * (i % 4)));
    }
}

// a - b into *out; returns the borrow.
static uint32_t subtract(const num_t *a, const num_t *b, num_t *out)
{
    uint64_t borrow = 0;
    for (int i = 0; i < WORDS; i++) {
        const uint64_t diff = (uint64_t)a->w[i] - b->w[i] - borrow;
        out->w[i] = (uint32_t)diff;
        borrow = (diff >> 32) & 1;
    }
    return (uint32_t)borrow;
}

// `take` 1: *a becomes *b, without a branch.
static void select_if(num_t *a, const num_t *b, uint32_t take)
{
    const uint32_t mask = 0u - take;
    for (int i = 0; i < WORDS; i++) {
        a->w[i] = (a->w[i] & ~mask) | (b->w[i] & mask);
    }
}

// value + carry * 2^768, which is below 2p, reduced mod p.
static num_t reduced(const num_t *value, uint32_t carry, const num_t *p)
{
    num_t out = *value;
    num_t less;
    const uint32_t borrow = subtract(value, p, &less);
    select_if(&out, &less, carry | (borrow ^ 1u));
    return out;
}

static num_t doubled(const num_t *value, const num_t *p)
{
    num_t out;
    uint32_t carry = 0;
    for (int i = 0; i < WORDS; i++) {
        out.w[i] = (value->w[i] << 1) | carry;
        carry = value->w[i] >> 31;
    }
    return reduced(&out, carry, p);
}

// a * b / 2^768 mod p. p is -1 mod 2^32 (its lowest word is all ones), so the
// factor that clears a word is that word itself.
static num_t multiply(const num_t *a, const num_t *b, const num_t *p)
{
    uint32_t t[WORDS + 2] = {0};
    for (int i = 0; i < WORDS; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < WORDS; j++) {
            const uint64_t sum = (uint64_t)a->w[j] * b->w[i] + t[j] + carry;
            t[j] = (uint32_t)sum;
            carry = sum >> 32;
        }
        uint64_t sum = (uint64_t)t[WORDS] + carry;
        t[WORDS] = (uint32_t)sum;
        t[WORDS + 1] = (uint32_t)(sum >> 32);
        const uint32_t m = t[0];
        carry = ((uint64_t)m * p->w[0] + t[0]) >> 32;
        for (int j = 1; j < WORDS; j++) {
            sum = (uint64_t)m * p->w[j] + t[j] + carry;
            t[j - 1] = (uint32_t)sum;
            carry = sum >> 32;
        }
        sum = (uint64_t)t[WORDS] + carry;
        t[WORDS - 1] = (uint32_t)sum;
        t[WORDS] = t[WORDS + 1] + (uint32_t)(sum >> 32);
    }
    num_t low;
    memcpy(low.w, t, sizeof(low.w));
    return reduced(&low, t[WORDS], p);
}

static num_t power(const num_t *base, const uint8_t secret[AKA_SP_DH_BYTES], const num_t *p)
{
    num_t one = {0};
    one.w[0] = 1;
    // 2^768 mod p and its square, by doubling.
    num_t r = one;
    for (int i = 0; i < BITS; i++) {
        r = doubled(&r, p);
    }
    num_t r2 = r;
    for (int i = 0; i < BITS; i++) {
        r2 = doubled(&r2, p);
    }
    const num_t mont = multiply(base, &r2, p);
    num_t acc = r; // one, in Montgomery form
    for (int bit = BITS - 1; bit >= 0; bit--) {
        acc = multiply(&acc, &acc, p);
        const num_t times = multiply(&acc, &mont, p);
        const uint8_t byte = secret[AKA_SP_DH_BYTES - 1 - bit / 8];
        select_if(&acc, &times, (byte >> (bit % 8)) & 1u);
    }
    return multiply(&acc, &one, p);
}

void aka_sp_dh_public(const uint8_t secret[AKA_SP_DH_BYTES], uint8_t out[AKA_SP_DH_BYTES])
{
    const num_t p = from_bytes(PRIME, sizeof(PRIME));
    num_t two = {0};
    two.w[0] = 2;
    const num_t result = power(&two, secret, &p);
    to_bytes(&result, out);
}

// In 2..p-2: what is left out gives a secret that anyone knows.
static bool usable(const num_t *peer, const num_t *p)
{
    num_t two = {0};
    two.w[0] = 2;
    num_t top = *p;
    top.w[0] -= 1; // p - 1; p's lowest word is all ones
    num_t unused;
    const bool at_least_two = subtract(peer, &two, &unused) == 0;
    const bool below_top = subtract(peer, &top, &unused) == 1;
    return at_least_two && below_top;
}

bool aka_sp_dh_shared(const uint8_t secret[AKA_SP_DH_BYTES], const uint8_t *peer,
                      size_t peer_len, uint8_t out[AKA_SP_DH_BYTES], size_t *out_len)
{
    *out_len = 0;
    if (peer == NULL || peer_len == 0 || peer_len > AKA_SP_DH_BYTES) {
        return false;
    }
    const num_t p = from_bytes(PRIME, sizeof(PRIME));
    const num_t base = from_bytes(peer, peer_len);
    if (!usable(&base, &p)) {
        return false;
    }
    const num_t result = power(&base, secret, &p);
    uint8_t full[AKA_SP_DH_BYTES];
    to_bytes(&result, full);
    size_t skip = 0;
    while (skip < sizeof(full) - 1 && full[skip] == 0) {
        skip++;
    }
    *out_len = sizeof(full) - skip;
    memcpy(out, full + skip, *out_len);
    return true;
}
