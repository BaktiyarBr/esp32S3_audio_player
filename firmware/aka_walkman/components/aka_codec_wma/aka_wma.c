// WMA 1 and 2 in ASF, mono or stereo: aka_asf.c finds the superframes, the
// fixed point decoder in rockbox/ turns them into samples. Plain C, tested on
// the host.
//
// The transform overlaps each frame with the next. So the first decoded frame
// is not audio and is dropped, and the last frame's other half is added at the
// end. Positions below count decoded samples; sample 0 of what is read is one
// frame into them.
#include <stdlib.h>
#include <string.h>

#include "aka_asf.h"
#include "aka_codec.h"
#include "esp_heap_caps.h"
#include "rockbox/wmadec.h"

#define OBJECT_MAX (64 * 1024) // one media object: one or a few superframes
// wmadec.h's full scale is 1 << 29, and its polarity is the opposite of the
// source's (and of ffmpeg's).
#define SAMPLE_SHIFT 2
#define SAMPLE_MAX (INT32_MAX >> SAMPLE_SHIFT)
// A seek starts this many superframes early, to refill the bit reservoir and
// the overlap of the transform.
#define SEEK_MARGIN_SUPERFRAMES 4
#define MS_PER_S 1000
#define WMA_BIT_DEPTH 16

typedef struct {
    aka_src_t *src;
    aka_asf_t asf;
    WMADecodeContext *dec;
    uint8_t *packet; // asf.packet_size bytes
    uint8_t *object; // OBJECT_MAX bytes, and room to over-read
    aka_asf_packet_t walk;
    uint64_t next_packet;
    size_t object_size; // of the object being put together
    size_t object_fill;
    uint32_t object_number;
    uint32_t object_time_ms;
    size_t ready;           // bytes of a whole object, 0 while there is none
    size_t superframe_at;   // of them, how many are taken
    const uint8_t *superframe;
    size_t superframe_len;
    int frames_left;        // of the superframe
    int frame_at;           // of the decoded frame in dec->frame_out
    int frame_count;
    bool tail_pending;      // the last frame's other half is still to come
    uint64_t position;      // of the next decoded sample
    uint64_t skip_to;       // samples before this are dropped
} wma_t;

// The context and the buffers are large; only the code is in on-chip memory.
static void *large_alloc(size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == NULL) {
        memory = heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
    }
    if (memory != NULL) {
        memset(memory, 0, bytes);
    }
    return memory;
}

static void wma_close(void *state)
{
    wma_t *wma = state;
    heap_caps_free(wma->dec);
    heap_caps_free(wma->packet);
    heap_caps_free(wma->object);
    free(wma);
}

static esp_err_t init_decoder(wma_t *wma)
{
    const aka_asf_t *asf = &wma->asf;
    if ((asf->codec_id != ASF_CODEC_ID_WMAV1 && asf->codec_id != ASF_CODEC_ID_WMAV2)
        || asf->channels < 1 || asf->channels > AKA_CODEC_CHANNELS_MAX || asf->block_align == 0
        || asf->block_align > MAX_CODED_SUPERFRAME_SIZE || asf->byte_rate == 0
        || asf->byte_rate > UINT32_MAX / 8) {
        return ESP_ERR_NOT_SUPPORTED; // WMA Pro, Lossless and Voice too
    }
    wma->dec = large_alloc(sizeof(*wma->dec));
    wma->packet = large_alloc(asf->packet_size);
    wma->object = large_alloc(OBJECT_MAX + OVERREAD_BYTES);
    if (wma->dec == NULL || wma->packet == NULL || wma->object == NULL) {
        return ESP_ERR_NO_MEM;
    }
    asf_waveformatex_t wfx = {
        .codec_id = asf->codec_id,
        .channels = asf->channels,
        .rate = asf->rate,
        .bitrate = asf->byte_rate * 8,
        .blockalign = asf->block_align,
        .bitspersample = asf->bits,
        .datalen = asf->extra_len,
    };
    memcpy(wfx.data, asf->extra, asf->extra_len);
    return wma_decode_init(wma->dec, &wfx) == 0 ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t wma_open(aka_src_t *src, void **state)
{
    wma_t *wma = calloc(1, sizeof(*wma));
    if (wma == NULL) {
        return ESP_ERR_NO_MEM;
    }
    wma->src = src;
    esp_err_t err = aka_asf_read_header(src, &wma->asf);
    if (err == ESP_OK) {
        err = init_decoder(wma);
    }
    if (err != ESP_OK) {
        wma_close(wma);
        return err;
    }
    wma->skip_to = (uint64_t)wma->dec->frame_len; // the priming frame
    *state = wma;
    return ESP_OK;
}

// From the duration in the header, so it is close but not exact.
static uint64_t total_frames(const wma_t *wma)
{
    return wma->asf.duration_ms * wma->asf.rate / MS_PER_S;
}

static esp_err_t wma_info(void *state, aka_codec_info_t *info)
{
    const wma_t *wma = state;
    *info = (aka_codec_info_t){
        .sample_rate = wma->asf.rate,
        .bit_depth = WMA_BIT_DEPTH,
        .channels = AKA_CODEC_CHANNELS_MAX, // mono is played on both
        .total_frames = total_frames(wma),
    };
    return ESP_OK;
}

// The next data packet into wma->packet. *end at the end of the data.
static esp_err_t read_packet(wma_t *wma, bool *end)
{
    *end = wma->asf.packets != 0 && wma->next_packet >= wma->asf.packets;
    if (*end) {
        return ESP_OK;
    }
    size_t got = 0;
    esp_err_t err = aka_src_read_full(wma->src, wma->packet, wma->asf.packet_size, &got);
    if (err != ESP_OK) {
        return err;
    }
    if (got == 0 && wma->asf.packets == 0) {
        *end = true;
        return ESP_OK;
    }
    if (got < wma->asf.packet_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    wma->next_packet++;
    return ESP_OK;
}

// Adds a piece to the object. A piece that does not follow the last one, as
// after a seek, drops the object.
static esp_err_t add_payload(wma_t *wma, const aka_asf_payload_t *piece)
{
    if (piece->offset == 0) {
        wma->object_size = piece->object_size != 0 ? piece->object_size : wma->asf.block_align;
        wma->object_number = piece->object;
        wma->object_time_ms = piece->time_ms;
        wma->object_fill = 0;
    } else if (wma->object_fill == 0 || piece->object != wma->object_number
               || piece->offset != wma->object_fill) {
        wma->object_fill = 0;
        return ESP_OK;
    }
    if (wma->object_size > OBJECT_MAX || piece->len > wma->object_size - wma->object_fill) {
        return ESP_FAIL;
    }
    memcpy(wma->object + wma->object_fill, piece->data, piece->len);
    wma->object_fill += piece->len;
    if (wma->object_fill == wma->object_size) {
        wma->ready = wma->object_size;
        wma->superframe_at = 0;
        wma->object_fill = 0;
    }
    return ESP_OK;
}

// Puts the next whole object together. wma->ready stays 0 at the end.
static esp_err_t next_object(wma_t *wma)
{
    wma->ready = 0;
    while (wma->ready == 0) {
        aka_asf_payload_t piece;
        bool done = false;
        esp_err_t err = aka_asf_packet_next(&wma->walk, &piece, &done);
        if (err == ESP_OK && !done && piece.stream == wma->asf.stream) {
            err = add_payload(wma, &piece);
        }
        if (err != ESP_OK) {
            return err;
        }
        if (!done) {
            continue;
        }
        bool end = false;
        err = read_packet(wma, &end);
        if (err != ESP_OK || end) {
            return err;
        }
        err = aka_asf_packet_open(&wma->walk, wma->packet, wma->asf.packet_size);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

static esp_err_t next_superframe(wma_t *wma)
{
    const size_t left = wma->ready - wma->superframe_at;
    wma->superframe = wma->object + wma->superframe_at;
    wma->superframe_len = left < wma->asf.block_align ? left : wma->asf.block_align;
    wma->superframe_at += wma->superframe_len;
    if (wma_decode_superframe_init(wma->dec, wma->superframe, (int)wma->superframe_len) < 0) {
        return ESP_FAIL;
    }
    wma->frames_left = wma->dec->nb_frames;
    return ESP_OK;
}

// The other half of the last frame, which nothing came to overlap.
static void take_tail(wma_t *wma)
{
    const int frame_len = wma->dec->frame_len;
    for (int channel = 0; channel < wma->asf.channels; channel++) {
        fixed32 *out = (*wma->dec->frame_out)[channel];
        memmove(out, out + frame_len, (size_t)frame_len * sizeof(*out));
    }
    wma->frame_count = frame_len;
    wma->tail_pending = false;
}

// Decodes one frame. wma->frame_count stays 0 at the end of the stream.
static esp_err_t next_frame(wma_t *wma)
{
    wma->frame_at = 0;
    wma->frame_count = 0;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && wma->frames_left <= 0) {
        if (wma->superframe_at >= wma->ready) {
            err = next_object(wma);
            if (err != ESP_OK) {
                return err;
            }
            if (wma->ready == 0) {
                if (wma->tail_pending) {
                    take_tail(wma);
                }
                return ESP_OK;
            }
        }
        err = next_superframe(wma);
    }
    if (err != ESP_OK) {
        return err;
    }
    const int count = wma_decode_superframe_frame(wma->dec, wma->superframe,
                                                  (int)wma->superframe_len);
    if (count < 0) {
        wma->frames_left = 0;
        return ESP_FAIL;
    }
    wma->frames_left--;
    wma->frame_count = count;
    wma->tail_pending = true;
    return ESP_OK;
}

static int32_t to_s32(fixed32 sample)
{
    if (sample < -SAMPLE_MAX) {
        return INT32_MAX;
    }
    if (sample > SAMPLE_MAX) {
        return INT32_MIN;
    }
    return (int32_t)((0u - (uint32_t)sample) << SAMPLE_SHIFT);
}

// Up to `room` frames of the decoded frame, as stereo. Returns how many.
static size_t take_frames(wma_t *wma, int32_t *out, size_t room)
{
    const size_t left = (size_t)(wma->frame_count - wma->frame_at);
    const size_t count = left < room ? left : room;
    const fixed32 *first = (*wma->dec->frame_out)[0] + wma->frame_at;
    const fixed32 *second = wma->asf.channels == 1 ? first
                                                   : (*wma->dec->frame_out)[1] + wma->frame_at;
    for (size_t i = 0; i < count; i++) {
        out[2 * i] = to_s32(first[i]);
        out[2 * i + 1] = to_s32(second[i]);
    }
    wma->frame_at += (int)count;
    wma->position += count;
    return count;
}

// Drops what a seek decoded before its target.
static void skip_frames(wma_t *wma)
{
    const uint64_t behind = wma->skip_to - wma->position;
    const uint64_t left = (uint64_t)(wma->frame_count - wma->frame_at);
    const uint64_t count = behind < left ? behind : left;
    wma->frame_at += (int)count;
    wma->position += count;
}

static esp_err_t wma_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    wma_t *wma = state;
    *got = 0;
    while (*got < max_frames) {
        if (wma->frame_at >= wma->frame_count) {
            esp_err_t err = next_frame(wma);
            if (err != ESP_OK) {
                return err;
            }
            if (wma->frame_count == 0) {
                break;
            }
        } else if (wma->position < wma->skip_to) {
            skip_frames(wma);
        } else {
            *got += take_frames(wma, frames + 2 * *got, max_frames - *got);
        }
    }
    return ESP_OK;
}

// Forgets everything that was carried from one superframe to the next.
static void reset_stream(wma_t *wma, uint64_t packet)
{
    wma->walk = (aka_asf_packet_t){0};
    wma->next_packet = packet;
    wma->object_fill = 0;
    wma->ready = 0;
    wma->superframe_at = 0;
    wma->frames_left = 0;
    wma->frame_at = 0;
    wma->frame_count = 0;
    wma->tail_pending = false;
    wma->dec->last_superframe_len = 0;
    wma->dec->last_bitoffset = 0;
    memset(wma->dec->frame_out_store, 0, sizeof(wma->dec->frame_out_store));
}

static esp_err_t go_to_packet(wma_t *wma, uint64_t packet)
{
    reset_stream(wma, packet);
    return aka_src_seek_to(wma->src, wma->asf.data_offset + packet * wma->asf.packet_size);
}

static uint64_t without_preroll(const wma_t *wma, uint32_t time_ms)
{
    return time_ms > wma->asf.preroll_ms ? time_ms - wma->asf.preroll_ms : 0;
}

// When the first object that starts at or after `packet` is presented. *found
// is false if the data ends before one.
static esp_err_t packet_time(wma_t *wma, uint64_t packet, uint64_t *time_ms, bool *found)
{
    *found = false;
    esp_err_t err = go_to_packet(wma, packet);
    while (err == ESP_OK && !*found) {
        bool end = false;
        err = read_packet(wma, &end);
        if (err != ESP_OK || end) {
            break;
        }
        err = aka_asf_packet_open(&wma->walk, wma->packet, wma->asf.packet_size);
        aka_asf_payload_t piece;
        bool done = false;
        while (err == ESP_OK && !*found) {
            err = aka_asf_packet_next(&wma->walk, &piece, &done);
            if (err != ESP_OK || done) {
                break;
            }
            *found = piece.stream == wma->asf.stream && piece.offset == 0;
            *time_ms = without_preroll(wma, piece.time_ms);
        }
    }
    return err == ESP_ERR_INVALID_SIZE ? ESP_OK : err;
}

// Whole packets that the file holds.
static uint64_t packets_present(wma_t *wma)
{
    const int64_t size = wma->src->size(wma->src);
    const uint64_t stored = size < 0 || (uint64_t)size < wma->asf.data_offset
                                ? UINT64_MAX
                                : ((uint64_t)size - wma->asf.data_offset) / wma->asf.packet_size;
    const uint64_t declared = wma->asf.packets != 0 ? wma->asf.packets : UINT32_MAX;
    return stored < declared ? stored : declared;
}

// The last packet that starts an object no later than `time_ms`, or 0.
static esp_err_t find_packet(wma_t *wma, uint64_t time_ms, uint64_t *packet)
{
    uint64_t low = 0;
    uint64_t high = packets_present(wma);
    while (high - low > 1) {
        const uint64_t middle = low + (high - low) / 2;
        uint64_t at = 0;
        bool found = false;
        esp_err_t err = packet_time(wma, middle, &at, &found);
        if (err != ESP_OK) {
            return err;
        }
        if (found && at <= time_ms) {
            low = middle;
        } else {
            high = middle;
        }
    }
    *packet = low;
    return ESP_OK;
}

// Starts decoding at `packet` and works out which sample comes out first.
static esp_err_t restart_at(wma_t *wma, uint64_t packet)
{
    esp_err_t err = go_to_packet(wma, packet);
    wma->position = 0;
    if (err != ESP_OK || packet == 0) {
        return err;
    }
    err = next_object(wma);
    if (err != ESP_OK || wma->ready == 0) {
        return err;
    }
    // Times are whole milliseconds; frames start on a multiple of their length.
    const uint64_t frame_len = (uint64_t)wma->dec->frame_len;
    const uint64_t sample = without_preroll(wma, wma->object_time_ms) * wma->asf.rate / MS_PER_S;
    wma->position = (sample + frame_len / 2) / frame_len * frame_len;
    return ESP_OK;
}

static esp_err_t wma_seek(void *state, uint64_t frame, uint64_t *got)
{
    wma_t *wma = state;
    if (!wma->src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uint64_t total = total_frames(wma);
    if (total != 0 && frame > total) {
        frame = total;
    }
    if (frame > UINT32_MAX) { // keeps the arithmetic below from overflowing
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uint64_t frame_len = (uint64_t)wma->dec->frame_len;
    // In decoded samples, so one frame later.
    const uint64_t target = frame - frame % frame_len + frame_len;
    const uint64_t target_ms = target * MS_PER_S / wma->asf.rate;
    const uint64_t margin_ms = (uint64_t)SEEK_MARGIN_SUPERFRAMES * MS_PER_S * wma->asf.block_align
                               / wma->asf.byte_rate;
    uint64_t packet = 0;
    esp_err_t err = ESP_OK;
    if (target_ms > margin_ms) {
        err = find_packet(wma, target_ms - margin_ms, &packet);
    }
    if (err == ESP_OK) {
        err = restart_at(wma, packet);
    }
    if (err != ESP_OK) {
        return err;
    }
    // The first frame after a restart has nothing to overlap with.
    const uint64_t first_good = wma->position + frame_len;
    wma->skip_to = target > first_good ? target : first_good;
    *got = wma->skip_to - frame_len;
    return ESP_OK;
}

static bool wma_probe(const uint8_t *head, size_t len)
{
    return len >= AKA_ASF_GUID_BYTES && memcmp(head, aka_asf_header_guid, AKA_ASF_GUID_BYTES) == 0;
}

static const struct aka_decoder_ops wma_ops = {
    .open = wma_open, .info = wma_info, .read = wma_read, .seek = wma_seek, .close = wma_close};

AKA_DECODER(wma, "wma", "audio/x-ms-wma audio/wma", wma_probe, &wma_ops);
