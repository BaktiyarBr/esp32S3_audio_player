// MPEG-1/2/2.5 Layer III: minimp3 decodes the frames that aka_mp3_stream finds.
// Positions count decoded samples, the encoder delay and padding included; the
// frame that holds a Xing/Info tag is not decoded. read() and seek() need about
// 16 KB of stack, which is where minimp3 keeps its work area.
#include <inttypes.h>
#include <string.h>

#include "aka_codec.h"
#include "aka_mp3_stream.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

#define TAG "codec"
#define OUT_CHANNELS 2
#define OUT_BIT_DEPTH 16
// How far the first frame may lie behind the ID3v2 tags.
#define OPEN_SKIP_BYTES (64 * 1024)
// Frames decoded and dropped after a seek: a frame may borrow bytes from the
// ones before it, and the filters need a frame or two to settle.
#define PRIME_FRAMES 10
// This many frames in a row without sound mean the data is damaged.
#define BAD_FRAMES_MAX 50

typedef struct {
    aka_mp3_stream_t stream;
    mp3dec_t decoder;
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME]; // the last decoded frame
    uint32_t pcm_frames;                        // in pcm
    uint32_t pcm_used;                          // of those, already handed out
    uint8_t pcm_channels;
    aka_mp3_header_t format;       // of the first frame
    aka_mp3_xing_t tag;            // zeros without one
    bool tagged;                   // the first frame holds the tag, not sound
    const uint8_t *pending;        // a frame found but not yet decoded
    aka_mp3_header_t pending_header;
    uint64_t next_frame; // index of the next audio frame to decode
    uint32_t bad_frames; // in a row
    bool finished;       // no more frames; `result` says why
    esp_err_t result;
} mp3_t;

// Takes the next frame from the stream, or finishes it.
static bool take_frame(mp3_t *mp3, const uint8_t **frame, aka_mp3_header_t *header)
{
    if (mp3->pending != NULL) {
        *frame = mp3->pending;
        *header = mp3->pending_header;
        mp3->pending = NULL;
        return true;
    }
    const esp_err_t err = aka_mp3_stream_next(&mp3->stream, SIZE_MAX, frame, header);
    if (*frame == NULL) {
        mp3->finished = true;
        mp3->result = err;
        return false;
    }
    return true;
}

// Decodes the next frame into pcm. A frame that gives no sound becomes silence,
// so that every frame counts for the same time.
static void decode_next(mp3_t *mp3)
{
    const uint8_t *frame = NULL;
    aka_mp3_header_t header;
    mp3->pcm_frames = 0;
    mp3->pcm_used = 0;
    if (!take_frame(mp3, &frame, &header)) {
        return;
    }
    mp3dec_frame_info_t info = {0};
    const int samples = mp3dec_decode_frame(&mp3->decoder, frame, header.frame_bytes, mp3->pcm,
                                            &info);
    if (samples == header.samples) {
        mp3->bad_frames = 0;
    } else {
        memset(mp3->pcm, 0, sizeof(mp3->pcm));
        mp3->bad_frames++;
    }
    mp3->pcm_frames = header.samples;
    mp3->pcm_channels = header.channels;
    mp3->next_frame++;
    if (mp3->bad_frames > BAD_FRAMES_MAX) {
        mp3->pcm_frames = 0;
        mp3->finished = true;
        mp3->result = ESP_FAIL;
    }
}

// Copies decoded samples out as left-aligned stereo; mono goes to both sides.
static size_t drain(mp3_t *mp3, int32_t *out, size_t max_frames)
{
    const size_t left = mp3->pcm_frames - mp3->pcm_used;
    const size_t count = left < max_frames ? left : max_frames;
    const unsigned channels = mp3->pcm_channels;
    const int16_t *in = mp3->pcm + (size_t)mp3->pcm_used * channels;
    for (size_t i = 0; i < count; i++) {
        out[i * OUT_CHANNELS] = (int32_t)((uint32_t)(uint16_t)in[i * channels] << 16);
        out[i * OUT_CHANNELS + 1] = (int32_t)((uint32_t)(uint16_t)in[i * channels + channels - 1]
                                              << 16);
    }
    mp3->pcm_used += (uint32_t)count;
    return count;
}

static esp_err_t mp3_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    mp3_t *mp3 = state;
    size_t done = 0;
    while (done < max_frames) {
        if (mp3->pcm_used < mp3->pcm_frames) {
            done += drain(mp3, frames + done * OUT_CHANNELS, max_frames - done);
        } else if (mp3->finished) {
            break;
        } else {
            decode_next(mp3);
        }
    }
    *got = done;
    const bool over = mp3->finished && mp3->pcm_used >= mp3->pcm_frames;
    return over ? mp3->result : ESP_OK;
}

// Back to the first audio frame.
static esp_err_t restart(mp3_t *mp3)
{
    esp_err_t err = aka_mp3_stream_rewind(&mp3->stream);
    if (err != ESP_OK) {
        return err;
    }
    mp3->pending = NULL;
    mp3->finished = false;
    mp3->result = ESP_OK;
    mp3->next_frame = 0;
    mp3dec_init(&mp3->decoder);
    const uint8_t *frame = NULL;
    aka_mp3_header_t header;
    if (mp3->tagged) {
        (void)take_frame(mp3, &frame, &header); // the tag's frame
    }
    return ESP_OK;
}

// Passes over frames without decoding them.
static void skip_frames(mp3_t *mp3, uint64_t index)
{
    const uint8_t *frame = NULL;
    aka_mp3_header_t header;
    while (mp3->next_frame < index && !mp3->finished) {
        if (take_frame(mp3, &frame, &header)) {
            mp3->next_frame++;
            mp3dec_init(&mp3->decoder); // what it remembers is from elsewhere
        }
    }
}

// Lands on the start of the codec frame that holds `frame`. Frame sizes vary, so
// the way there is by reading every frame header.
static esp_err_t mp3_seek(void *state, uint64_t frame, uint64_t *got)
{
    mp3_t *mp3 = state;
    const uint64_t target = frame / mp3->format.samples;
    if (target < mp3->next_frame) {
        esp_err_t err = restart(mp3);
        if (err != ESP_OK) {
            return err;
        }
    } else if (mp3->bad_frames > BAD_FRAMES_MAX) { // a read error stays
        mp3->finished = false; // gave up on damaged frames; there may be good ones on
        mp3->result = ESP_OK;
    }
    mp3->bad_frames = 0; // the count starts again wherever this lands
    if (target > PRIME_FRAMES) {
        skip_frames(mp3, target - PRIME_FRAMES);
    }
    while (mp3->next_frame < target && !mp3->finished) {
        decode_next(mp3);
    }
    mp3->pcm_frames = 0;
    mp3->pcm_used = 0;
    if (mp3->finished && mp3->result == ESP_FAIL) {
        return ESP_FAIL;
    }
    *got = mp3->next_frame * mp3->format.samples;
    return ESP_OK;
}

static esp_err_t mp3_info(void *state, aka_codec_info_t *info)
{
    const mp3_t *mp3 = state;
    *info = (aka_codec_info_t){
        .sample_rate = mp3->format.sample_rate,
        .bit_depth = OUT_BIT_DEPTH,
        .channels = OUT_CHANNELS,
        .total_frames = (uint64_t)mp3->tag.frames * mp3->format.samples,
        // As the LAME tag has them: the decoder's own delay is not added.
        .encoder_delay = mp3->tag.delay,
        .encoder_padding = mp3->tag.padding,
    };
    return ESP_OK;
}

// Finds the first frame and reads the tag it may hold.
static esp_err_t read_start(mp3_t *mp3, aka_src_t *src)
{
    esp_err_t err = aka_mp3_stream_open(&mp3->stream, src);
    if (err != ESP_OK) {
        return err;
    }
    const uint8_t *frame = NULL;
    err = aka_mp3_stream_next(&mp3->stream, OPEN_SKIP_BYTES, &frame, &mp3->format);
    if (frame == NULL) {
        return err == ESP_OK || err == ESP_ERR_NOT_FOUND ? ESP_ERR_NOT_SUPPORTED : err;
    }
    mp3->tagged = aka_mp3_parse_xing(frame, mp3->format.frame_bytes, &mp3->tag);
    if (!mp3->tagged) {
        mp3->pending = frame;
        mp3->pending_header = mp3->format;
    }
    return ESP_OK;
}

static void mp3_close(void *state)
{
    heap_caps_free(state);
}

static esp_err_t mp3_open(aka_src_t *src, void **state)
{
    // PSRAM, or internal memory on a board without it.
    mp3_t *mp3 = heap_caps_malloc(sizeof(*mp3), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (mp3 == NULL) {
        mp3 = heap_caps_malloc(sizeof(*mp3), MALLOC_CAP_DEFAULT);
    }
    if (mp3 == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(mp3, 0, sizeof(*mp3));
    mp3dec_init(&mp3->decoder);
    esp_err_t err = read_start(mp3, src);
    if (err != ESP_OK) {
        mp3_close(mp3);
        return err;
    }
    ESP_LOGI(TAG, "mp3 delay=%" PRIu32 " padding=%" PRIu32, mp3->tag.delay, mp3->tag.padding);
    *state = mp3;
    return ESP_OK;
}

static const struct aka_decoder_ops mp3_ops = {
    .open = mp3_open, .info = mp3_info, .read = mp3_read, .seek = mp3_seek, .close = mp3_close};

AKA_DECODER(mp3, "mp3", "audio/mpeg", aka_mp3_probe, &mp3_ops);
