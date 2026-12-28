#include <stdbool.h>
#include <string.h>

#include "aka_flac.h"
#include "aka_snap_decode.h"
#include "esp_heap_caps.h"
#ifndef AKA_SNAP_NO_OPUS
#include "opus.h"
#endif

#define CHANNELS 2
#define BLOCK_FRAMES 1024
#define OPUS_RATE 48000
#define OPUS_FRAMES_MAX 5760 // 120 ms, the longest packet
#define OPUS_MAGIC 0x4F505553u
#define OPUS_HEADER_BYTES 12
#define RIFF_BYTES 12
#define FMT_BYTES 16
#define FLAC_HEADER_MIN 6
#define FLAC_FRAME_MIN 8
// Two seconds at 192 kHz. A chunk is some 20 ms; one of endless tiny constant
// frames would keep the task busy for minutes.
#define FLAC_CHUNK_FRAMES_MAX 384000

typedef enum { KIND_PCM, KIND_FLAC, KIND_OPUS } kind_t;

struct aka_snap_decoder {
    kind_t kind;
    uint8_t channels;       // of the source: 1 or 2
    uint8_t sample_bytes;   // PCM: one sample's container
    uint8_t shift;          // PCM: up to a left-aligned 32-bit sample
    aka_flac_frames_t *flac;
#ifndef AKA_SNAP_NO_OPUS
    OpusDecoder *opus;
    opus_int16 *opus_pcm;
#endif
    int32_t block[BLOCK_FRAMES * CHANNELS];
};

static void *allocate(size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory != NULL) {
        memset(memory, 0, bytes);
    }
    return memory;
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) | (uint32_t)get16(p + 2) << 16;
}

// ---------------- what the codec headers say ----------------

static esp_err_t output_format(aka_snap_decoder_t *decoder, uint32_t rate, unsigned bits,
                               unsigned channels, aka_snap_format_t *format)
{
    if (channels < 1 || channels > CHANNELS || bits < 8 || bits > 32) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    decoder->channels = (uint8_t)channels;
    *format = (aka_snap_format_t){.rate = rate,
                                  .bits = (uint8_t)(bits <= 16   ? 16
                                                    : bits <= 24 ? 24
                                                                 : 32)};
    return ESP_OK;
}

// A RIFF WAVE header. The server keeps 24 bits in 4 bytes whatever the block
// size in the header says.
static esp_err_t open_pcm(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                          aka_snap_format_t *format)
{
    if (len < RIFF_BYTES || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        return ESP_FAIL;
    }
    size_t at = RIFF_BYTES;
    while (at + 8 <= len) {
        const uint32_t size = get32(data + at + 4);
        if (memcmp(data + at, "fmt ", 4) == 0) {
            if (size < FMT_BYTES || len - at - 8 < FMT_BYTES) {
                return ESP_FAIL;
            }
            const uint8_t *fmt = data + at + 8;
            const unsigned bits = get16(fmt + 14);
            if (bits != 16 && bits != 24 && bits != 32) {
                return ESP_ERR_NOT_SUPPORTED;
            }
            decoder->sample_bytes = bits == 16 ? 2 : 4;
            decoder->shift = (uint8_t)(bits == 16 ? 16 : bits == 24 ? 8 : 0);
            return output_format(decoder, get32(fmt + 4), bits, get16(fmt + 2), format);
        }
        if (size > len - at - 8) {
            break;
        }
        at += 8 + (size_t)size;
    }
    return ESP_FAIL;
}

static esp_err_t open_flac(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                           aka_snap_format_t *format)
{
    const esp_err_t err = aka_flac_frames_open(data, len, &decoder->flac);
    if (err != ESP_OK) {
        return err == ESP_ERR_NO_MEM || err == ESP_ERR_NOT_SUPPORTED ? err : ESP_FAIL;
    }
    aka_codec_info_t info;
    aka_flac_frames_info(decoder->flac, &info);
    // Always stereo from here on: aka_codec_flac doubles a mono stream.
    return output_format(decoder, info.sample_rate, info.bit_depth, CHANNELS, format);
}

#ifndef AKA_SNAP_NO_OPUS
static esp_err_t open_opus(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                           aka_snap_format_t *format)
{
    if (len < OPUS_HEADER_BYTES || get32(data) != OPUS_MAGIC) {
        return ESP_FAIL;
    }
    const uint32_t rate = get32(data + 4);
    const unsigned channels = get16(data + 10);
    if (rate != OPUS_RATE) {
        return ESP_ERR_NOT_SUPPORTED; // the server encodes at 48 kHz only
    }
    decoder->opus = allocate((size_t)opus_decoder_get_size(CHANNELS));
    decoder->opus_pcm = allocate(OPUS_FRAMES_MAX * CHANNELS * sizeof(*decoder->opus_pcm));
    if (decoder->opus == NULL || decoder->opus_pcm == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (opus_decoder_init(decoder->opus, OPUS_RATE, CHANNELS) != OPUS_OK) {
        return ESP_FAIL;
    }
    return output_format(decoder, rate, 16, channels, format);
}
#endif

esp_err_t aka_snap_decoder_open(const aka_snap_codec_header_t *header, aka_snap_decoder_t **out,
                                aka_snap_format_t *format)
{
    *out = NULL;
    esp_err_t (*open)(aka_snap_decoder_t *, const uint8_t *, size_t, aka_snap_format_t *);
    kind_t kind;
    if (strcmp(header->codec, "pcm") == 0) {
        open = open_pcm;
        kind = KIND_PCM;
    } else if (strcmp(header->codec, "flac") == 0) {
        open = open_flac;
        kind = KIND_FLAC;
#ifndef AKA_SNAP_NO_OPUS
    } else if (strcmp(header->codec, "opus") == 0) {
        open = open_opus;
        kind = KIND_OPUS;
#endif
    } else {
        return ESP_ERR_NOT_SUPPORTED;
    }
    aka_snap_decoder_t *decoder = allocate(sizeof(*decoder));
    if (decoder == NULL) {
        return ESP_ERR_NO_MEM;
    }
    decoder->kind = kind;
    const esp_err_t err = open(decoder, header->data, header->len, format);
    if (err != ESP_OK) {
        aka_snap_decoder_close(decoder);
        return err;
    }
    *out = decoder;
    return ESP_OK;
}

void aka_snap_decoder_close(aka_snap_decoder_t *decoder)
{
    if (decoder == NULL) {
        return;
    }
    aka_flac_frames_close(decoder->flac);
#ifndef AKA_SNAP_NO_OPUS
    heap_caps_free(decoder->opus);
    heap_caps_free(decoder->opus_pcm);
#endif
    heap_caps_free(decoder);
}

// ---------------- PCM ----------------

static int32_t pcm_sample(const aka_snap_decoder_t *decoder, const uint8_t *p)
{
    const uint32_t raw = decoder->sample_bytes == 2 ? get16(p) : get32(p);
    return (int32_t)(raw << decoder->shift);
}

static esp_err_t decode_pcm(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                            aka_snap_emit_fn emit, void *ctx)
{
    const size_t frame_bytes = (size_t)decoder->sample_bytes * decoder->channels;
    const size_t frames = len / frame_bytes;
    const size_t right = decoder->channels > 1 ? decoder->sample_bytes : 0; // mono twice
    for (size_t done = 0; done < frames;) {
        const size_t left = frames - done;
        const size_t n = left < BLOCK_FRAMES ? left : BLOCK_FRAMES;
        const uint8_t *p = data + done * frame_bytes;
        for (size_t i = 0; i < n; i++, p += frame_bytes) {
            decoder->block[2 * i] = pcm_sample(decoder, p);
            decoder->block[2 * i + 1] = pcm_sample(decoder, p + right);
        }
        emit(ctx, decoder->block, n, done);
        done += n;
    }
    return len % frame_bytes == 0 ? ESP_OK : ESP_FAIL;
}

// ---------------- FLAC ----------------

static uint8_t crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (uint8_t)(crc & 0x80 ? crc << 1 ^ 0x07 : crc << 1);
        }
    }
    return crc;
}

// The CRC-16 of a frame (polynomial 0x8005), half a byte at a time.
static uint16_t crc16(uint16_t crc, uint8_t byte)
{
    static const uint16_t TABLE[16] = {0x0000, 0x8005, 0x800f, 0x000a, 0x801b, 0x001e,
                                       0x0014, 0x8011, 0x8033, 0x0036, 0x003c, 0x8039,
                                       0x0028, 0x802d, 0x8027, 0x0022};
    crc = (uint16_t)(crc << 4 ^ TABLE[(crc >> 12 ^ byte >> 4) & 0x0f]);
    return (uint16_t)(crc << 4 ^ TABLE[(crc >> 12 ^ byte) & 0x0f]);
}

// Bytes of the number that a frame header holds in the manner of UTF-8, 0 if
// this is none.
static size_t coded_len(const uint8_t *p, size_t len)
{
    size_t ones = 0;
    while (ones < 8 && (p[0] & (0x80 >> ones)) != 0) {
        ones++;
    }
    const size_t total = ones == 0 ? 1 : ones;
    if (ones == 1 || ones == 8 || total > len) {
        return 0;
    }
    for (size_t i = 1; i < total; i++) {
        if ((p[i] & 0xc0) != 0x80) {
            return 0;
        }
    }
    return total;
}

static bool frame_header(const uint8_t *p, size_t len)
{
    if (len < FLAC_HEADER_MIN || p[0] != 0xff || (p[1] & 0xfe) != 0xf8) {
        return false;
    }
    const unsigned block = p[2] >> 4;
    const unsigned rate = p[2] & 0x0f;
    if (block == 0 || rate == 15 || p[3] >> 4 > 10 || (p[3] & 1) != 0) {
        return false;
    }
    const size_t number = coded_len(p + 4, len - 4);
    if (number == 0) {
        return false;
    }
    size_t at = 4 + number;
    at += block == 6 ? 1 : block == 7 ? 2 : 0;
    at += rate == 12 ? 1 : rate == 13 || rate == 14 ? 2 : 0;
    return at < len && crc8(p, at) == p[at];
}

size_t aka_snap_flac_frame_len(const uint8_t *data, size_t len)
{
    uint16_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        // Over a whole frame, its own CRC-16 at the end included, this is 0.
        if (i >= FLAC_FRAME_MIN && crc == 0 && frame_header(data + i, len - i)) {
            return i;
        }
        crc = crc16(crc, data[i]);
    }
    return len;
}

static esp_err_t decode_flac(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                             aka_snap_emit_fn emit, void *ctx)
{
    size_t offset = 0;
    while (len > 0) {
        const size_t frame = aka_snap_flac_frame_len(data, len);
        if (aka_flac_frames_decode(decoder->flac, data, frame) != ESP_OK) {
            return ESP_FAIL;
        }
        for (;;) {
            const size_t n = aka_flac_frames_read(decoder->flac, decoder->block, BLOCK_FRAMES);
            if (n == 0) {
                break;
            }
            emit(ctx, decoder->block, n, offset);
            offset += n;
            if (offset > FLAC_CHUNK_FRAMES_MAX) {
                return ESP_FAIL;
            }
        }
        data += frame;
        len -= frame;
    }
    return ESP_OK;
}

// ---------------- Opus ----------------

#ifndef AKA_SNAP_NO_OPUS
static esp_err_t decode_opus(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                             aka_snap_emit_fn emit, void *ctx)
{
    if (len == 0 || len > AKA_SNAP_PAYLOAD_MAX) {
        return ESP_FAIL;
    }
    const int got = opus_decode(decoder->opus, data, (opus_int32)len, decoder->opus_pcm,
                                OPUS_FRAMES_MAX, 0);
    if (got < 0) {
        return ESP_FAIL;
    }
    for (size_t done = 0; done < (size_t)got;) {
        const size_t left = (size_t)got - done;
        const size_t n = left < BLOCK_FRAMES ? left : BLOCK_FRAMES;
        const opus_int16 *from = decoder->opus_pcm + done * CHANNELS;
        for (size_t i = 0; i < n * CHANNELS; i++) {
            decoder->block[i] = (int32_t)((uint32_t)(uint16_t)from[i] << 16);
        }
        emit(ctx, decoder->block, n, done);
        done += n;
    }
    return ESP_OK;
}
#endif

esp_err_t aka_snap_decoder_decode(aka_snap_decoder_t *decoder, const uint8_t *data, size_t len,
                                  aka_snap_emit_fn emit, void *ctx)
{
    switch (decoder->kind) {
    case KIND_PCM: return decode_pcm(decoder, data, len, emit, ctx);
    case KIND_FLAC: return decode_flac(decoder, data, len, emit, ctx);
#ifndef AKA_SNAP_NO_OPUS
    case KIND_OPUS: return decode_opus(decoder, data, len, emit, ctx);
#endif
    default: return ESP_FAIL;
    }
}
