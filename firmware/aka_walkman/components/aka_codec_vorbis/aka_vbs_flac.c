// FLAC in a container, with the frame decoder of aka_codec_flac. The frame
// headers say exactly where each frame belongs, which the container's
// millisecond timestamps do not. Plain C, tested on the host.
#include <string.h>

#include "aka_flac.h"
#include "aka_vbs_codec.h"
#include "aka_vbs_priv.h"

#define MAGIC_BYTES 4
#define STREAMINFO_AT 8 // behind "fLaC" and the block header
#define STREAMINFO_BYTES 34
#define FRAME_HEADER_MIN 5
#define CODED_NUMBER_BYTES_MAX 7
#define SCRATCH_FRAMES 64
#define FRAME_OVERHEAD_BYTES (4 * 1024)

typedef struct {
    aka_vbs_codec_t base;
    aka_flac_frames_t *frames;
    uint32_t block_frames; // the block size of a stream where it is fixed
    uint32_t pending;      // frames of the decoded block not yet handed out
} flac_t;

typedef struct {
    uint64_t number; // of the first frame of the block
    uint32_t block;
} frame_header_t;

// The number in a frame header, coded like a long UTF-8 character.
static bool coded_number(const uint8_t *data, size_t len, uint64_t *number, size_t *used)
{
    const uint8_t first = data[0];
    unsigned ones = 0;
    while (ones < 8 && (first & (0x80 >> ones)) != 0) {
        ones++;
    }
    if (ones == 1 || ones > CODED_NUMBER_BYTES_MAX) {
        return false;
    }
    const size_t bytes = ones == 0 ? 1 : ones;
    if (len < bytes) {
        return false;
    }
    uint64_t value = first & (0xff >> (ones + 1));
    for (size_t i = 1; i < bytes; i++) {
        if ((data[i] & 0xc0) != 0x80) {
            return false;
        }
        value = value << 6 | (data[i] & 0x3f);
    }
    *number = value;
    *used = bytes;
    return true;
}

static bool parse_header(const flac_t *flac, const uint8_t *data, size_t len,
                         frame_header_t *header)
{
    if (len < FRAME_HEADER_MIN || data[0] != 0xff || (data[1] & 0xfe) != 0xf8) {
        return false;
    }
    const bool numbers_samples = (data[1] & 1) != 0;
    const unsigned code = data[2] >> 4;
    uint64_t number = 0;
    size_t used = 0;
    if (!coded_number(data + 4, len - 4, &number, &used)) {
        return false;
    }
    const uint8_t *extra = data + 4 + used;
    const size_t left = len - 4 - used;
    uint32_t block = 0;
    if (code == 1) {
        block = 192;
    } else if (code >= 2 && code <= 5) {
        block = 576u << (code - 2);
    } else if (code == 6 && left >= 1) {
        block = extra[0] + 1u;
    } else if (code == 7 && left >= 2) {
        block = aka_vbs_be16(extra) + 1u;
    } else if (code >= 8) {
        block = 256u << (code - 8);
    } else {
        return false;
    }
    *header = (frame_header_t){.number = numbers_samples ? number : number * flac->block_frames,
                               .block = block};
    return true;
}

static esp_err_t flac_decode(aka_vbs_codec_t *codec, const uint8_t *data, size_t len)
{
    flac_t *flac = (flac_t *)codec;
    flac->pending = 0;
    frame_header_t header;
    if (!parse_header(flac, data, len, &header)) {
        return ESP_FAIL;
    }
    const esp_err_t err = aka_flac_frames_decode(flac->frames, data, len);
    if (err != ESP_OK) {
        // The container gave the whole frame, so a short one is damaged.
        return err == ESP_ERR_INVALID_SIZE ? ESP_FAIL : err;
    }
    flac->pending = header.block;
    return ESP_OK;
}

static uint32_t flac_available(aka_vbs_codec_t *codec)
{
    return ((const flac_t *)codec)->pending;
}

static void flac_take(aka_vbs_codec_t *codec, int32_t *stereo, uint32_t count)
{
    flac_t *flac = (flac_t *)codec;
    int32_t scratch[SCRATCH_FRAMES * AKA_VBS_OUT_CHANNELS];
    uint32_t done = 0;
    while (done < count) {
        const uint32_t left = count - done;
        const size_t got =
            stereo != NULL ? aka_flac_frames_read(
                                 flac->frames, stereo + (size_t)done * AKA_VBS_OUT_CHANNELS, left)
                           : aka_flac_frames_read(flac->frames, scratch,
                                                  left < SCRATCH_FRAMES ? left : SCRATCH_FRAMES);
        if (got == 0) {
            break;
        }
        done += (uint32_t)got;
    }
    flac->pending -= count;
}

static uint32_t flac_measure(aka_vbs_codec_t *codec, const uint8_t *data, size_t len,
                             uint32_t *carry)
{
    (void)carry;
    frame_header_t header;
    return parse_header((const flac_t *)codec, data, len, &header) ? header.block : 0;
}

static int64_t flac_number(const aka_vbs_codec_t *codec, const uint8_t *data, size_t len)
{
    frame_header_t header;
    return parse_header((const flac_t *)codec, data, len, &header) ? (int64_t)header.number : -1;
}

static void flac_reset(aka_vbs_codec_t *codec)
{
    ((flac_t *)codec)->pending = 0;
}

static void flac_close(aka_vbs_codec_t *codec)
{
    flac_t *flac = (flac_t *)codec;
    aka_flac_frames_close(flac->frames);
    heap_caps_free(flac);
}

static const struct aka_vbs_codec_ops ops = {.decode = flac_decode,
                                             .available = flac_available,
                                             .take = flac_take,
                                             .measure = flac_measure,
                                             .number = flac_number,
                                             .reset = flac_reset,
                                             .close = flac_close};

esp_err_t aka_vbs_flac_open(const aka_vbs_setup_t *setup, aka_vbs_codec_t **out)
{
    const uint8_t *head = setup->head;
    // STREAMINFO is always the first block.
    if (setup->head_len < STREAMINFO_AT + STREAMINFO_BYTES || memcmp(head, "fLaC", MAGIC_BYTES) != 0
        || (head[4] & 0x7f) != 0) {
        return ESP_FAIL;
    }
    flac_t *flac = aka_vbs_zalloc(sizeof(*flac));
    if (flac == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = aka_flac_frames_open(head, setup->head_len, &flac->frames);
    if (err != ESP_OK) {
        heap_caps_free(flac);
        return err;
    }
    aka_codec_info_t info;
    aka_flac_frames_info(flac->frames, &info);
    const uint8_t *streaminfo = head + STREAMINFO_AT;
    const uint32_t block_max = aka_vbs_be16(streaminfo + 2);
    const unsigned channels = ((streaminfo[12] >> 1) & 7) + 1u;
    flac->block_frames = aka_vbs_be16(streaminfo);
    flac->base = (aka_vbs_codec_t){
        .ops = &ops,
        .sample_rate = info.sample_rate,
        .bit_depth = info.bit_depth,
        .total_frames = info.total_frames,
        // An uncompressible block, with room for the headers.
        .packet_bytes = (size_t)block_max * channels * 4 + FRAME_OVERHEAD_BYTES,
    };
    *out = &flac->base;
    return ESP_OK;
}
