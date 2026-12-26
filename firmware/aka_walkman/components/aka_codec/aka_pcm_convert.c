// Sample conversion. Every loop runs from the last sample to the first, so that
// it can work in place: a 32-bit output never lands on a narrower sample that
// is still to be read. Plain C for a little-endian CPU, tested on the host.
#include <string.h>

#include "aka_pcm.h"

#define S32_SCALE 2147483648.0f

uint16_t aka_pcm_le16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}

uint32_t aka_pcm_le32(const uint8_t *bytes)
{
    return (uint32_t)aka_pcm_le16(bytes) | (uint32_t)aka_pcm_le16(bytes + 2) << 16;
}

uint16_t aka_pcm_be16(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] << 8 | bytes[1]);
}

uint32_t aka_pcm_be32(const uint8_t *bytes)
{
    return (uint32_t)aka_pcm_be16(bytes) << 16 | aka_pcm_be16(bytes + 2);
}

size_t aka_pcm_sample_bytes(aka_pcm_format_t format)
{
    switch (format) {
    case AKA_PCM_U8:
    case AKA_PCM_S8: return 1;
    case AKA_PCM_S16LE:
    case AKA_PCM_S16BE: return 2;
    case AKA_PCM_S24LE:
    case AKA_PCM_S24BE: return 3;
    default: return 4;
    }
}

static int32_t from_float(uint32_t bits)
{
    float value;
    memcpy(&value, &bits, sizeof(value));
    if (value >= 1.0f) {
        return INT32_MAX;
    }
    if (value <= -1.0f) {
        return INT32_MIN;
    }
    return value == value ? (int32_t)(value * S32_SCALE) : 0; // NaN is silence
}

#define CONVERT(width, expression)                        \
    for (size_t i = count; i-- > 0;) {                    \
        const uint8_t *in = bytes + i * (width);          \
        dst[i] = (int32_t)(expression);                   \
    }

static void convert_narrow(int32_t *dst, const uint8_t *bytes, size_t count,
                           aka_pcm_format_t format)
{
    switch (format) {
    case AKA_PCM_U8: CONVERT(1, (uint32_t)(in[0] ^ 0x80) << 24); break;
    case AKA_PCM_S8: CONVERT(1, (uint32_t)in[0] << 24); break;
    case AKA_PCM_S16LE: CONVERT(2, (uint32_t)aka_pcm_le16(in) << 16); break;
    default: CONVERT(2, (uint32_t)aka_pcm_be16(in) << 16); break;
    }
}

// 24-bit little-endian is what hi-res files hold: four samples are three words.
static void convert_s24le(int32_t *dst, const uint8_t *bytes, size_t count)
{
    const bool aligned = ((uintptr_t)bytes & 3) == 0;
    const size_t grouped = aligned ? count - count % 4 : 0;
    for (size_t i = count; i-- > grouped;) {
        const uint8_t *in = bytes + i * 3;
        dst[i] = (int32_t)((uint32_t)in[0] << 8 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 24);
    }
    const uint32_t *words = (const uint32_t *)(const void *)bytes;
    for (size_t i = grouped; i > 0; i -= 4) {
        const uint32_t *in = words + (i / 4 - 1) * 3;
        const uint32_t a = in[0], b = in[1], c = in[2];
        dst[i - 4] = (int32_t)(a << 8);
        dst[i - 3] = (int32_t)(b << 16 | (a >> 16 & 0xff00));
        dst[i - 2] = (int32_t)(c << 24 | (b >> 8 & 0x00ffff00));
        dst[i - 1] = (int32_t)(c & 0xffffff00);
    }
}

void aka_pcm_to_s32(int32_t *dst, const void *src, size_t count, aka_pcm_format_t format)
{
    const uint8_t *bytes = src;
    switch (format) {
    case AKA_PCM_S24LE:
        convert_s24le(dst, bytes, count);
        break;
    case AKA_PCM_S24BE:
        CONVERT(3, (uint32_t)in[0] << 24 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 8);
        break;
    case AKA_PCM_S32LE:
        if (src != dst) {
            memcpy(dst, src, count * sizeof(*dst));
        }
        break;
    case AKA_PCM_S32BE: CONVERT(4, aka_pcm_be32(in)); break;
    case AKA_PCM_F32LE: CONVERT(4, from_float(aka_pcm_le32(in))); break;
    default:
        convert_narrow(dst, bytes, count, format);
        break;
    }
}
