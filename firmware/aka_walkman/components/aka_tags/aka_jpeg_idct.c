// The integer inverse DCTs of the IJG library (jidctint.c and jidctred.c), so
// that a thumbnail has the same pixels as one made with libjpeg on a PC.
// This software is based in part on the work of the Independent JPEG Group.
// Plain C, tested on the host.
#include "aka_jpeg_priv.h"

#define CONST_BITS 13
#define PASS1_BITS 2
// Damaged data must not overflow either pass, so both inputs are limited, far
// above what a picture can hold: coefficients, and the values between the
// passes, which stay near 4096 for real pictures.
#define COEFFICIENT_LIMIT 4095
#define WORK_LIMIT 16383

static int32_t clamp(int32_t x, int32_t limit)
{
    return x > limit ? limit : x < -limit ? -limit : x;
}

static int32_t descale(int32_t x, int bits)
{
    return (x + (1 << (bits - 1))) >> bits;
}

static uint8_t sample(int32_t x)
{
    x += 128;
    return x < 0 ? 0 : x > 255 ? 255 : (uint8_t)x;
}

// The 8-point transform of jidctint.c, of in[0], in[step], ... in[7 * step],
// before the final descale.
static void transform8(const int32_t *in, int step, int32_t out[8])
{
    int32_t z2 = in[2 * step];
    int32_t z3 = in[6 * step];
    int32_t z1 = (z2 + z3) * 4433;
    const int32_t tmp2 = z1 - z3 * 15137;
    const int32_t tmp3 = z1 + z2 * 6270;
    const int32_t tmp0 = (in[0] + in[4 * step]) * (1 << CONST_BITS);
    const int32_t tmp1 = (in[0] - in[4 * step]) * (1 << CONST_BITS);
    const int32_t even[4] = {tmp0 + tmp3, tmp1 + tmp2, tmp1 - tmp2, tmp0 - tmp3};

    int32_t odd0 = in[7 * step];
    int32_t odd1 = in[5 * step];
    int32_t odd2 = in[3 * step];
    int32_t odd3 = in[step];
    z1 = odd0 + odd3;
    z2 = odd1 + odd2;
    z3 = odd0 + odd2;
    int32_t z4 = odd1 + odd3;
    const int32_t z5 = (z3 + z4) * 9633;
    odd0 *= 2446;
    odd1 *= 16819;
    odd2 *= 25172;
    odd3 *= 12299;
    z1 *= -7373;
    z2 *= -20995;
    z3 = z3 * -16069 + z5;
    z4 = z4 * -3196 + z5;
    odd0 += z1 + z3;
    odd1 += z2 + z4;
    odd2 += z2 + z3;
    odd3 += z1 + z4;
    const int32_t odd[4] = {odd3, odd2, odd1, odd0};
    for (int i = 0; i < 4; i++) {
        out[i] = even[i] + odd[i];
        out[7 - i] = even[i] - odd[i];
    }
}

// The 4-point transform of jidctred.c; term 4 is not used.
static void transform4(const int32_t *in, int step, int32_t out[4])
{
    const int32_t tmp0 = in[0] * (1 << (CONST_BITS + 1));
    const int32_t tmp2 = in[2 * step] * 15137 - in[6 * step] * 6270;
    const int32_t even0 = tmp0 + tmp2;
    const int32_t even1 = tmp0 - tmp2;
    const int32_t z1 = in[7 * step];
    const int32_t z2 = in[5 * step];
    const int32_t z3 = in[3 * step];
    const int32_t z4 = in[step];
    const int32_t odd1 = -z1 * 1730 + z2 * 11893 - z3 * 17799 + z4 * 8697;
    const int32_t odd0 = -z1 * 4176 - z2 * 4926 + z3 * 7373 + z4 * 20995;
    out[0] = even0 + odd0;
    out[3] = even0 - odd0;
    out[1] = even1 + odd1;
    out[2] = even1 - odd1;
}

// The 2-point transform of jidctred.c; only terms 0, 1, 3, 5 and 7.
static void transform2(const int32_t *in, int step, int32_t out[2])
{
    const int32_t even = in[0] * (1 << (CONST_BITS + 2));
    const int32_t odd = -in[7 * step] * 5906 + in[5 * step] * 6967 - in[3 * step] * 10426
                        + in[step] * 29692;
    out[0] = even + odd;
    out[1] = even - odd;
}

// Columns into `work`, then rows: size x size samples. `extra` is what the
// reduced transforms add to the descale of 8 points.
static void two_passes(const int32_t in[64], int size, uint8_t out[64])
{
    void (*const transform)(const int32_t *, int, int32_t *) = size == 8   ? transform8
                                                               : size == 4 ? transform4
                                                                           : transform2;
    const int extra = size == 8 ? 0 : size == 4 ? 1 : 2;
    int32_t work[64] = {0};
    int32_t column[8];
    for (int x = 0; x < 8; x++) {
        transform(in + x, 8, column);
        for (int y = 0; y < size; y++) {
            const int32_t value = descale(column[y], CONST_BITS - PASS1_BITS + extra);
            work[y * 8 + x] = clamp(value, WORK_LIMIT);
        }
    }
    for (int y = 0; y < size; y++) {
        int32_t row[8];
        transform(work + y * 8, 1, row);
        for (int x = 0; x < size; x++) {
            out[y * size + x] = sample(descale(row[x], CONST_BITS + PASS1_BITS + 3 + extra));
        }
    }
}

static int32_t dequantize(int16_t coefficient, uint16_t quant)
{
    const int32_t step = quant > COEFFICIENT_LIMIT ? COEFFICIENT_LIMIT : quant;
    return clamp(coefficient * step, COEFFICIENT_LIMIT);
}

void aka_jpeg_idct(const int16_t block[64], const uint16_t quant[64], int size, uint8_t out[64])
{
    if (size == 1) {
        out[0] = sample(descale(dequantize(block[0], quant[0]), 3));
        return;
    }
    int32_t in[64];
    for (int i = 0; i < 64; i++) {
        in[i] = dequantize(block[i], quant[i]);
    }
    two_passes(in, size, out);
}
