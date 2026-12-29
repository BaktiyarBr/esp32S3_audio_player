// Monkey's Audio (versions 3.97 to 3.99, mono or stereo), bit exact:
// aka_ape_header.c reads the file's layout, the decoder in demac/ turns frames
// into samples. Every frame's checksum is compared, so damage is reported.
// Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_ape_header.h"
#include "aka_codec.h"
#include "demac/decoder.h"
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"

#define CHUNK_BLOCKS 1024 // decoded in one go
// Compressed bytes held in memory. A chunk takes at most 2 * 16 bytes a block,
// even from damaged data, so the decoder never reads past what is there.
#define WINDOW_BYTES (96 * 1024)
#define CHUNK_INPUT_MAX (48 * 1024)
// Kept behind the decoder: the next frame can start in a word it has read, and a
// source that cannot seek cannot fetch it again.
#define WINDOW_BACK_BYTES 8
#define SAMPLE_BYTES_MAX 3

typedef struct {
    aka_src_t *src;
    aka_ape_header_t header;
    uint32_t *seek_table;
    struct ape_ctx_t *ctx;
    int32_t *decoded[AKA_CODEC_CHANNELS_MAX];
    uint8_t *packed; // a chunk as WAV data, for the checksum
    uint8_t *window; // WINDOW_BYTES of the file, zeros past its end
    uint64_t window_at;
    size_t window_len; // bytes of them that the file holds
    uint64_t at;       // of the decoder, a word of the file
    int first_byte;    // in that word, 3 (first) to 0
    uint64_t end;      // of the file, once known
    uint32_t frame;    // the next to start
    uint32_t blocks_left; // of the started frame
    uint32_t checksum;    // of its decoded blocks
    uint32_t chunk_at;
    uint32_t chunk_len;
    uint64_t skip; // blocks to drop after a seek
} ape_t;

static uint64_t total_frames(const ape_t *ape)
{
    return (uint64_t)(ape->header.frames - 1) * ape->header.blocks_per_frame
           + ape->header.final_frame_blocks;
}

// Hot buffers in on-chip memory if there is room for them.
static void *fast_alloc(size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return memory != NULL ? memory : heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
}

static void *large_alloc(size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return memory != NULL ? memory : heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
}

static void ape_close(void *state)
{
    ape_t *ape = state;
    if (ape->ctx != NULL) {
        for (int i = 0; i < APE_FILTER_STAGES; i++) {
            heap_caps_free(ape->ctx->filter_buffers[i]);
        }
    }
    for (int i = 0; i < AKA_CODEC_CHANNELS_MAX; i++) {
        heap_caps_free(ape->decoded[i]);
    }
    heap_caps_free(ape->ctx);
    heap_caps_free(ape->seek_table);
    heap_caps_free(ape->packed);
    heap_caps_free(ape->window);
    free(ape);
}

static esp_err_t alloc_buffers(ape_t *ape)
{
    ape->ctx = fast_alloc(sizeof(*ape->ctx));
    if (ape->ctx == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(ape->ctx, 0, sizeof(*ape->ctx));
    ape->ctx->fileversion = (int16_t)ape->header.version;
    ape->ctx->compressiontype = ape->header.compression;
    ape->ctx->channels = ape->header.channels;
    bool ok = true;
    for (int i = 0; i < APE_FILTER_STAGES; i++) {
        const size_t entries = ape_filter_entries(ape->header.compression, i);
        if (entries > 0) {
            ape->ctx->filter_buffers[i] = fast_alloc(entries * sizeof(filter_int));
            ok = ok && ape->ctx->filter_buffers[i] != NULL;
        }
    }
    for (int i = 0; i < AKA_CODEC_CHANNELS_MAX; i++) {
        ape->decoded[i] = fast_alloc(CHUNK_BLOCKS * sizeof(int32_t));
        ok = ok && ape->decoded[i] != NULL;
    }
    ape->packed = fast_alloc(CHUNK_BLOCKS * AKA_CODEC_CHANNELS_MAX * SAMPLE_BYTES_MAX);
    ape->window = large_alloc(WINDOW_BYTES);
    ape->seek_table = large_alloc(ape->header.frames * sizeof(*ape->seek_table));
    ok = ok && ape->packed != NULL && ape->window != NULL && ape->seek_table != NULL;
    return ok ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t read_seek_table(ape_t *ape)
{
    esp_err_t err = aka_src_seek_to(ape->src, ape->header.seek_table_offset);
    if (err != ESP_OK) {
        return err;
    }
    const size_t bytes = ape->header.frames * sizeof(*ape->seek_table);
    size_t got = 0;
    err = aka_src_read_full(ape->src, ape->seek_table, bytes, &got); // little-endian CPU
    if (err == ESP_OK && got < bytes) {
        err = ESP_ERR_INVALID_SIZE;
    }
    return err;
}

static esp_err_t ape_open(aka_src_t *src, void **state)
{
    ape_t *ape = calloc(1, sizeof(*ape));
    if (ape == NULL) {
        return ESP_ERR_NO_MEM;
    }
    ape->src = src;
    const int64_t size = src->size(src);
    ape->end = size < 0 ? UINT64_MAX : (uint64_t)size;
    esp_err_t err = aka_ape_read_header(src, &ape->header);
    if (err == ESP_OK) {
        err = alloc_buffers(ape);
    }
    if (err == ESP_OK) {
        err = read_seek_table(ape);
    }
    if (err != ESP_OK) {
        ape_close(ape);
        return err;
    }
    *state = ape;
    return ESP_OK;
}

static esp_err_t ape_info(void *state, aka_codec_info_t *info)
{
    const ape_t *ape = state;
    *info = (aka_codec_info_t){
        .sample_rate = ape->header.sample_rate,
        .bit_depth = (uint8_t)ape->header.bits,
        .channels = AKA_CODEC_CHANNELS_MAX, // mono is played on both
        .total_frames = total_frames(ape),
    };
    return ESP_OK;
}

// Makes the window hold the compressed data of the next chunk.
static esp_err_t fill_window(ape_t *ape)
{
    const uint64_t held = ape->window_at + ape->window_len;
    if (ape->at >= ape->window_at && ape->at <= held
        && (ape->at + CHUNK_INPUT_MAX <= held || held >= ape->end)
        && ape->at - ape->window_at + CHUNK_INPUT_MAX <= WINDOW_BYTES) {
        return ESP_OK;
    }
    uint64_t from = ape->at;
    size_t kept = 0;
    if (ape->at >= ape->window_at && ape->at <= held) {
        const uint64_t behind = ape->at - ape->window_at;
        from -= behind < WINDOW_BACK_BYTES ? behind : WINDOW_BACK_BYTES;
        kept = (size_t)(held - from);
        memmove(ape->window, ape->window + (from - ape->window_at), kept);
    } else {
        esp_err_t err = aka_src_seek_to(ape->src, ape->at);
        if (err != ESP_OK) {
            return err;
        }
    }
    size_t got = 0;
    esp_err_t err = aka_src_read_full(ape->src, ape->window + kept, WINDOW_BYTES - kept, &got);
    if (err != ESP_OK) {
        return err;
    }
    ape->window_at = from;
    ape->window_len = kept + got;
    if (ape->window_len < WINDOW_BYTES) {
        memset(ape->window + ape->window_len, 0, WINDOW_BYTES - ape->window_len);
        ape->end = ape->window_at + ape->window_len;
    }
    return ESP_OK;
}

// Moves past what the decoder has read. ESP_ERR_INVALID_SIZE if that was past
// the end of the file; its last word may be incomplete.
static esp_err_t consume(ape_t *ape, int bytes)
{
    ape->at += (uint64_t)bytes;
    const uint64_t next = ape->at + (uint64_t)(3 - ape->first_byte);
    return next > ape->end && next - ape->end > 3 ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

// What a wrong checksum means: a frame that ran out at the end of the file was
// cut off, any other is damaged.
static esp_err_t checksum_failure(const ape_t *ape)
{
    return ape->end - ape->at <= WINDOW_BACK_BYTES ? ESP_ERR_INVALID_SIZE : ESP_FAIL;
}

// The decoder reads 32-bit words, highest byte first, counted from the first
// frame, so a frame may start inside one.
static esp_err_t start_frame(ape_t *ape)
{
    const uint64_t first = ape->header.first_frame_offset;
    const uint64_t offset = ape->frame == 0 ? first : ape->seek_table[ape->frame];
    if (offset < first) {
        return ESP_FAIL;
    }
    if (offset >= ape->end) {
        return ESP_ERR_INVALID_SIZE;
    }
    const unsigned into_word = (unsigned)(offset - first) & 3u;
    ape->at = offset - into_word;
    ape->first_byte = 3 - (int)into_word;
    esp_err_t err = fill_window(ape);
    if (err != ESP_OK) {
        return err;
    }
    const bool last = ape->frame == ape->header.frames - 1;
    ape->blocks_left = last ? ape->header.final_frame_blocks : ape->header.blocks_per_frame;
    ape->ctx->currentframeblocks = (int)ape->blocks_left;
    ape->checksum = 0;
    ape->frame++;
    int consumed = 0;
    init_frame_decoder(ape->ctx, ape->window + (ape->at - ape->window_at), &ape->first_byte,
                       &consumed);
    return consume(ape, consumed);
}

// The checksum is over the samples as the original WAV file held them.
static uint32_t add_to_checksum(ape_t *ape, uint32_t checksum, uint32_t blocks)
{
    const unsigned width = ape->header.bits / 8u;
    const uint32_t bias = width == 1 ? 0x80 : 0; // 8-bit WAV is unsigned
    uint8_t *out = ape->packed;
    for (uint32_t i = 0; i < blocks; i++) {
        for (unsigned channel = 0; channel < ape->header.channels; channel++) {
            const uint32_t sample = (uint32_t)ape->decoded[channel][i] + bias;
            for (unsigned byte = 0; byte < width; byte++) {
                *out++ = (uint8_t)(sample >> (8 * byte));
            }
        }
    }
    return esp_rom_crc32_le(checksum, ape->packed, (uint32_t)(out - ape->packed));
}

// The next chunk, from the current frame or the one after it. ape->chunk_len
// stays 0 at the end of the file.
static esp_err_t next_chunk(ape_t *ape)
{
    ape->chunk_at = 0;
    ape->chunk_len = 0;
    if (ape->blocks_left == 0) {
        if (ape->frame >= ape->header.frames) {
            return ESP_OK;
        }
        esp_err_t err = start_frame(ape);
        if (err != ESP_OK) {
            return err;
        }
    }
    esp_err_t err = fill_window(ape);
    if (err != ESP_OK) {
        return err;
    }
    const uint32_t blocks = ape->blocks_left < CHUNK_BLOCKS ? ape->blocks_left : CHUNK_BLOCKS;
    int consumed = 0;
    decode_chunk(ape->ctx, ape->window + (ape->at - ape->window_at), &ape->first_byte, &consumed,
                 ape->decoded[0], ape->decoded[1], (int)blocks);
    err = consume(ape, consumed);
    if (err != ESP_OK) {
        return err;
    }
    ape->checksum = add_to_checksum(ape, ape->checksum, blocks);
    ape->blocks_left -= blocks;
    if (ape->blocks_left == 0 && ape->checksum >> 1 != ape->ctx->CRC) {
        return checksum_failure(ape);
    }
    ape->chunk_len = blocks;
    return ESP_OK;
}

// Up to `room` frames of the chunk, as stereo. Returns how many.
static size_t take_frames(ape_t *ape, int32_t *out, size_t room)
{
    const size_t left = ape->chunk_len - ape->chunk_at;
    const size_t count = left < room ? left : room;
    const unsigned shift = 32u - ape->header.bits;
    const int32_t *first = ape->decoded[0] + ape->chunk_at;
    const int32_t *second = ape->decoded[ape->header.channels - 1] + ape->chunk_at;
    for (size_t i = 0; i < count; i++) {
        out[2 * i] = (int32_t)((uint32_t)first[i] << shift);
        out[2 * i + 1] = (int32_t)((uint32_t)second[i] << shift);
    }
    ape->chunk_at += (uint32_t)count;
    return count;
}

static esp_err_t ape_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    ape_t *ape = state;
    *got = 0;
    while (*got < max_frames) {
        if (ape->chunk_at >= ape->chunk_len) {
            esp_err_t err = next_chunk(ape);
            if (err != ESP_OK) {
                return err;
            }
            if (ape->chunk_len == 0) {
                break;
            }
        } else if (ape->skip > 0) {
            const uint32_t left = ape->chunk_len - ape->chunk_at;
            const uint32_t count = ape->skip < left ? (uint32_t)ape->skip : left;
            ape->chunk_at += count;
            ape->skip -= count;
        } else {
            *got += take_frames(ape, frames + 2 * *got, max_frames - *got);
        }
    }
    return ESP_OK;
}

// Lands on the sample: decodes from the start of its frame and drops the rest.
static esp_err_t ape_seek(void *state, uint64_t frame, uint64_t *got)
{
    ape_t *ape = state;
    if (!ape->src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uint64_t total = total_frames(ape);
    if (frame > total) {
        frame = total;
    }
    ape->blocks_left = 0;
    ape->chunk_at = 0;
    ape->chunk_len = 0;
    ape->skip = 0;
    if (frame == total) {
        ape->frame = ape->header.frames;
    } else {
        ape->frame = (uint32_t)(frame / ape->header.blocks_per_frame);
        ape->skip = frame % ape->header.blocks_per_frame;
    }
    *got = frame;
    return ESP_OK;
}

static bool ape_probe(const uint8_t *head, size_t len)
{
    return len >= 4 && memcmp(head, "MAC ", 4) == 0;
}

static const struct aka_decoder_ops ape_ops = {
    .open = ape_open, .info = ape_info, .read = ape_read, .seek = ape_seek, .close = ape_close};

AKA_DECODER(ape, "ape", "audio/x-ape audio/ape", ape_probe, &ape_ops);
