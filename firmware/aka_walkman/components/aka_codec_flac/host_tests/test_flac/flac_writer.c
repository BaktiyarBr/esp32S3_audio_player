#include <string.h>

#include "flac_writer.h"

#define CRC8_POLY 0x07
#define CRC16_POLY 0x8005
#define SYNC_FIXED_BLOCKS 0xfff8
#define BLOCK_SIZE_IN_16_BITS 7
#define SUBFRAME_VERBATIM 0x02

static unsigned bit_at; // bits used in the last byte, 0 to 7

static void put_bits(flac_file_t *file, uint64_t value, unsigned bits)
{
    while (bits-- > 0) {
        if (bit_at == 0) {
            file->data[file->len++] = 0;
        }
        file->data[file->len - 1] |= (uint8_t)(((value >> bits) & 1) << (7 - bit_at));
        bit_at = (bit_at + 1) % 8;
    }
}

static unsigned crc(const uint8_t *data, size_t len, unsigned width, unsigned poly)
{
    unsigned value = 0;
    for (size_t i = 0; i < len; i++) {
        value ^= (unsigned)data[i] << (width - 8);
        for (int bit = 0; bit < 8; bit++) {
            value = value << 1 ^ ((value >> (width - 1) & 1) ? poly : 0);
        }
        value &= (1u << width) - 1;
    }
    return value;
}

int32_t flac_sample(const flac_spec_t *spec, unsigned channel, uint32_t index)
{
    const uint32_t noise = (index * 2654435761u) ^ (channel * 40503u + 12345u);
    return (int32_t)(noise << (32 - spec->bits));
}

// Frame numbers are coded as UTF-8; the tests stay below 2048 frames.
static void put_number(flac_file_t *file, uint32_t number)
{
    if (number < 0x80) {
        put_bits(file, number, 8);
        return;
    }
    put_bits(file, 0xc0 | number >> 6, 8);
    put_bits(file, 0x80 | (number & 0x3f), 8);
}

static void put_frame(flac_file_t *file, const flac_spec_t *spec, uint32_t number)
{
    const size_t start = file->len;
    const uint32_t first = number * spec->block;
    const uint32_t left = spec->samples - first;
    const uint32_t count = left < spec->block ? left : spec->block;
    put_bits(file, SYNC_FIXED_BLOCKS, 16);
    put_bits(file, BLOCK_SIZE_IN_16_BITS, 4);
    put_bits(file, 0, 4); // rate: as in STREAMINFO
    put_bits(file, spec->channels - 1, 4);
    put_bits(file, 0, 4); // sample size as in STREAMINFO, and a reserved bit
    put_number(file, number);
    put_bits(file, count - 1, 16);
    put_bits(file, crc(file->data + start, file->len - start, 8, CRC8_POLY), 8);
    for (unsigned channel = 0; channel < spec->channels; channel++) {
        put_bits(file, SUBFRAME_VERBATIM, 8);
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t sample = (uint32_t)flac_sample(spec, channel, first + i);
            put_bits(file, sample >> (32 - spec->bits), spec->bits);
        }
    }
    bit_at = 0;
    put_bits(file, crc(file->data + start, file->len - start, 16, CRC16_POLY), 16);
}

static void put_streaminfo(flac_file_t *file, const flac_spec_t *spec)
{
    put_bits(file, spec->padding > 0 ? 0 : 0x80, 8); // STREAMINFO, the last or not
    put_bits(file, 34, 24);
    put_bits(file, spec->block, 16);
    put_bits(file, spec->block, 16);
    put_bits(file, 0, 48); // frame sizes: unknown
    put_bits(file, spec->rate, 20);
    put_bits(file, spec->channels - 1, 3);
    put_bits(file, spec->bits - 1, 5);
    put_bits(file, spec->declared, 36);
    put_bits(file, 0, 64); // no MD5
    put_bits(file, 0, 64);
}

void flac_write(flac_file_t *file, const flac_spec_t *spec)
{
    file->len = 0;
    file->frames = 0;
    bit_at = 0;
    memcpy(file->data, "fLaC", 4);
    file->len = 4;
    put_streaminfo(file, spec);
    if (spec->padding > 0) {
        put_bits(file, 0x81, 8); // the last metadata block, PADDING
        put_bits(file, spec->padding, 24);
        memset(file->data + file->len, 0, spec->padding);
        file->len += spec->padding;
    }
    file->header_len = file->len;
    for (uint32_t at = 0; at < spec->samples; at += spec->block) {
        file->frame_at[file->frames] = file->len;
        put_frame(file, spec, (uint32_t)file->frames);
        file->frames++;
    }
    file->frame_at[file->frames] = file->len;
}
