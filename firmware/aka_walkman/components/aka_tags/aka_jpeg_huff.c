// JPEG's byte stream, bit reader and Huffman codes. Plain C, tested on the host.
#include <string.h>

#include "aka_jpeg_priv.h"

int aka_bits_byte(aka_bits_t *bits)
{
    if (bits->at == bits->len) {
        bits->len = aka_stream_read(bits->stream, bits->buffer, sizeof(bits->buffer));
        bits->at = 0;
        if (bits->len == 0) {
            return -1;
        }
    }
    return bits->buffer[bits->at++];
}

// The byte after a 0xFF, past any fill bytes.
static int after_ff(aka_bits_t *bits)
{
    int c = aka_bits_byte(bits);
    while (c == 0xff) {
        c = aka_bits_byte(bits);
    }
    return c;
}

int aka_bits_marker(aka_bits_t *bits)
{
    if (bits->marker != 0) {
        const int marker = bits->marker;
        bits->marker = 0;
        return marker;
    }
    for (int c = aka_bits_byte(bits); c >= 0; c = aka_bits_byte(bits)) {
        if (c != 0xff) {
            continue;
        }
        const int code = after_ff(bits);
        if (code != 0) {
            return code;
        }
    }
    return -1;
}

void aka_bits_reset(aka_bits_t *bits)
{
    bits->acc = 0;
    bits->bits = 0;
    bits->starved = 0;
}

// A byte of scan data; zeros once a marker or the end of the file is reached.
static uint8_t scan_byte(aka_bits_t *bits)
{
    if (bits->marker == 0) {
        const int c = aka_bits_byte(bits);
        if (c >= 0 && c != 0xff) {
            return (uint8_t)c;
        }
        if (c == 0xff) {
            const int code = after_ff(bits);
            if (code == 0) {
                return 0xff; // a stuffed zero
            }
            bits->marker = code > 0 ? (uint8_t)code : 0;
        }
    }
    bits->starved++;
    return 0;
}

static void fill(aka_bits_t *bits)
{
    while (bits->bits <= 24) {
        bits->acc = bits->acc << 8 | scan_byte(bits);
        bits->bits += 8;
    }
}

static uint32_t peek(const aka_bits_t *bits, int count)
{
    return (bits->acc >> (bits->bits - count)) & ((1u << count) - 1);
}

uint32_t aka_bits_get(aka_bits_t *bits, int count)
{
    if (count == 0) {
        return 0;
    }
    if (bits->bits < count) {
        fill(bits);
    }
    const uint32_t value = peek(bits, count);
    bits->bits -= count;
    return value;
}

int aka_bits_value(aka_bits_t *bits, int size)
{
    if (size == 0) {
        return 0;
    }
    const int value = (int)aka_bits_get(bits, size);
    return value < (1 << (size - 1)) ? value - (1 << size) + 1 : value;
}

bool aka_huff_build(aka_huff_t *table, const uint8_t counts[16], const uint8_t *symbols,
                    int total)
{
    if (total > (int)sizeof(table->symbols)) {
        return false;
    }
    memset(table, 0, sizeof(*table));
    memcpy(table->symbols, symbols, (size_t)total);
    int32_t code = 0;
    int index = 0;
    for (int length = 1; length <= 16; length++) {
        const int count = counts[length - 1];
        if (code + count > (1 << length) || index + count > total) {
            return false;
        }
        table->offset[length] = index - code;
        table->max_code[length] = count > 0 ? code + count - 1 : -1;
        for (int i = 0; i < count; i++, code++, index++) {
            if (length > AKA_HUFF_FAST_BITS) {
                continue;
            }
            const int spare = AKA_HUFF_FAST_BITS - length;
            for (int j = 0; j < 1 << spare; j++) {
                table->fast[(code << spare) | j] = (uint16_t)(length << 8 | symbols[index]);
            }
        }
        code <<= 1;
    }
    return index == total;
}

int aka_huff_decode(aka_bits_t *bits, const aka_huff_t *table)
{
    if (bits->bits < 16) {
        fill(bits);
    }
    const uint16_t entry = table->fast[peek(bits, AKA_HUFF_FAST_BITS)];
    if (entry != 0) {
        bits->bits -= entry >> 8;
        return entry & 0xff;
    }
    for (int length = AKA_HUFF_FAST_BITS + 1; length <= 16; length++) {
        const int32_t code = (int32_t)peek(bits, length);
        if (code <= table->max_code[length]) {
            bits->bits -= length;
            return table->symbols[(code + table->offset[length]) & 0xff];
        }
    }
    return -1;
}
