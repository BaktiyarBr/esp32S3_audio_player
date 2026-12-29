// WavPack: lossless, and hybrid without its correction file. libwavpack (in
// libwavpack/) reads the stream through the byte source. Its block buffer is
// allocated once, so decoding does not allocate. More than two channels: the
// first stereo pair. Plain C, tested on the host.
#include <stdio.h> // SEEK_SET and friends
#include <stdlib.h>
#include <string.h>

#include "aka_codec.h"
#include "esp_log.h"
#include "libwavpack/wavpack.h"

#define TAG "codec"
#define ERROR_BYTES 80 // what libwavpack writes into
#define SAMPLE_RATE_MAX 768000
#define S32_SCALE 2147483648.0f

typedef struct {
    WavpackContext *wpc;
    aka_src_t *src;
    int pushed_back; // one byte given back by the library, or -1
    bool read_failed;
    bool ran_out;  // a read came back short
    bool no_seek;  // after a failed seek the library's state is unusable
    bool at_end;   // a seek went to the end
    uint64_t position;
    uint64_t total; // 0 if unknown
    int errors;     // damaged blocks already reported
} wv_t;

static int32_t wv_read_bytes(void *id, void *data, int32_t count)
{
    wv_t *wv = id;
    uint8_t *out = data;
    int32_t done = 0;
    if (count > 0 && wv->pushed_back >= 0) {
        out[done++] = (uint8_t)wv->pushed_back;
        wv->pushed_back = -1;
    }
    size_t got = 0;
    if (done < count
        && aka_src_read_full(wv->src, out + done, (size_t)(count - done), &got) != ESP_OK) {
        wv->read_failed = true;
    }
    done += (int32_t)got;
    wv->ran_out = wv->ran_out || done < count;
    return done;
}

static int32_t wv_write_bytes(void *id, void *data, int32_t count)
{
    (void)id;
    (void)data;
    (void)count;
    return 0;
}

static int64_t wv_get_pos(void *id)
{
    const wv_t *wv = id;
    return (int64_t)wv->src->tell(wv->src) - (wv->pushed_back >= 0 ? 1 : 0);
}

static int wv_set_pos_abs(void *id, int64_t position)
{
    wv_t *wv = id;
    wv->pushed_back = -1;
    return position >= 0 && aka_src_seek_to(wv->src, (uint64_t)position) == ESP_OK ? 0 : -1;
}

static int64_t wv_get_length(void *id)
{
    const wv_t *wv = id;
    const int64_t size = wv->src->size(wv->src);
    return size < 0 ? 0 : size;
}

static int wv_set_pos_rel(void *id, int64_t delta, int mode)
{
    const int64_t from = mode == SEEK_SET   ? 0
                         : mode == SEEK_CUR ? wv_get_pos(id)
                                            : wv_get_length(id);
    return wv_set_pos_abs(id, from + delta);
}

static int wv_push_back_byte(void *id, int byte)
{
    ((wv_t *)id)->pushed_back = byte & 0xff;
    return byte;
}

static int wv_can_seek(void *id)
{
    return ((const wv_t *)id)->src->seekable ? 1 : 0;
}

static int wv_truncate_here(void *id)
{
    (void)id;
    return -1;
}

static int wv_stream_close(void *id)
{
    (void)id; // the codec closes the source
    return 0;
}

static WavpackStreamReader64 reader = {
    .read_bytes = wv_read_bytes,
    .write_bytes = wv_write_bytes,
    .get_pos = wv_get_pos,
    .set_pos_abs = wv_set_pos_abs,
    .set_pos_rel = wv_set_pos_rel,
    .push_back_byte = wv_push_back_byte,
    .get_length = wv_get_length,
    .can_seek = wv_can_seek,
    .truncate_here = wv_truncate_here,
    .close = wv_stream_close,
};

static void wv_close(void *state)
{
    wv_t *wv = state;
    if (wv->wpc != NULL) {
        WavpackCloseFile(wv->wpc);
    }
    free(wv);
}

static esp_err_t open_error(const wv_t *wv, const char *message)
{
    if (wv->read_failed) {
        return ESP_FAIL;
    }
    if (strstr(message, "memory") != NULL) {
        return ESP_ERR_NO_MEM;
    }
    // DSD and the formats of WavPack 3 are left out of the build.
    return wv->ran_out ? ESP_ERR_INVALID_SIZE : ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t open_stream(wv_t *wv)
{
    char message[ERROR_BYTES] = "";
    wv->wpc = WavpackOpenFileInputEx64(&reader, wv, NULL, message, OPEN_2CH_MAX | OPEN_NORMALIZE,
                                       0);
    if (wv->wpc == NULL) {
        return open_error(wv, message);
    }
    const uint32_t rate = WavpackGetSampleRate(wv->wpc);
    const int bytes = WavpackGetBytesPerSample(wv->wpc);
    if (rate == 0 || rate > SAMPLE_RATE_MAX || bytes < 1 || bytes > 4) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    // The library writes every channel it counts into a buffer of two. It only
    // counts more than two here if the first block denies that others follow.
    if (WavpackGetReducedChannels(wv->wpc) > AKA_CODEC_CHANNELS_MAX) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const int64_t total = WavpackGetNumSamples64(wv->wpc);
    wv->total = total > 0 ? (uint64_t)total : 0;
    if (WavpackGetNumChannels(wv->wpc) > AKA_CODEC_CHANNELS_MAX) {
        ESP_LOGW(TAG, "warn downmix");
    }
    return ESP_OK;
}

static esp_err_t wv_open(aka_src_t *src, void **state)
{
    wv_t *wv = calloc(1, sizeof(*wv));
    if (wv == NULL) {
        return ESP_ERR_NO_MEM;
    }
    wv->src = src;
    wv->pushed_back = -1;
    esp_err_t err = open_stream(wv);
    if (err != ESP_OK) {
        wv_close(wv);
        return err;
    }
    *state = wv;
    return ESP_OK;
}

static esp_err_t wv_info(void *state, aka_codec_info_t *info)
{
    const wv_t *wv = state;
    *info = (aka_codec_info_t){
        .sample_rate = WavpackGetSampleRate(wv->wpc),
        .bit_depth = (uint8_t)WavpackGetBitsPerSample(wv->wpc),
        .channels = AKA_CODEC_CHANNELS_MAX, // mono is played on both
        .total_frames = wv->total,
    };
    return ESP_OK;
}

static int32_t from_float(int32_t bits)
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

// From the library's right justified samples, or floats, to left aligned ones.
static void to_s32(const wv_t *wv, int32_t *samples, size_t count)
{
    if ((WavpackGetMode(wv->wpc) & MODE_FLOAT) != 0) {
        for (size_t i = 0; i < count; i++) {
            samples[i] = from_float(samples[i]);
        }
        return;
    }
    const unsigned shift = 32u - 8u * (unsigned)WavpackGetBytesPerSample(wv->wpc);
    for (size_t i = 0; shift != 0 && i < count; i++) {
        samples[i] = (int32_t)((uint32_t)samples[i] << shift);
    }
}

// In place, from the last frame to the first.
static void mono_to_stereo(int32_t *samples, size_t frames)
{
    for (size_t i = frames; i-- > 0;) {
        samples[2 * i] = samples[2 * i + 1] = samples[i];
    }
}

// Whether the stream gave less than it should have.
static esp_err_t check_read(wv_t *wv, size_t got, size_t wanted)
{
    if (wv->read_failed) {
        return ESP_FAIL;
    }
    const bool cut = got < wanted
                     && (wv->total != 0 ? wv->position < wv->total
                                        : WavpackGetErrorMessage(wv->wpc)[0] != '\0');
    if (cut) {
        return ESP_ERR_INVALID_SIZE;
    }
    const int errors = WavpackGetNumErrors(wv->wpc);
    if (errors > wv->errors) {
        wv->errors = errors;
        return ESP_FAIL; // a damaged block, which the library mutes
    }
    return ESP_OK;
}

static esp_err_t wv_read(void *state, int32_t *frames, size_t max_frames, size_t *got)
{
    wv_t *wv = state;
    *got = 0;
    if (wv->no_seek) {
        return ESP_FAIL;
    }
    size_t wanted = max_frames < UINT32_MAX ? max_frames : UINT32_MAX;
    if (wv->total != 0) {
        const uint64_t left = wv->total > wv->position ? wv->total - wv->position : 0;
        wanted = left < wanted ? (size_t)left : wanted;
    }
    if (wv->at_end || wanted == 0) {
        return ESP_OK;
    }
    // The buffer holds two channels, so it holds what the library writes.
    const size_t count = WavpackUnpackSamples(wv->wpc, frames, (uint32_t)wanted);
    const unsigned channels = (unsigned)WavpackGetReducedChannels(wv->wpc);
    to_s32(wv, frames, count * channels);
    if (channels == 1) {
        mono_to_stereo(frames, count);
    }
    wv->position += count;
    *got = count;
    return check_read(wv, count, wanted);
}

static esp_err_t wv_seek(void *state, uint64_t frame, uint64_t *got)
{
    wv_t *wv = state;
    if (!wv->src->seekable || wv->total == 0 || wv->no_seek) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    wv->at_end = frame >= wv->total;
    if (wv->at_end) {
        frame = wv->total; // the library cannot go there
    } else {
        wv->ran_out = false;
        if (!WavpackSeekSample64(wv->wpc, (int64_t)frame)) {
            wv->no_seek = true;
            return wv->ran_out ? ESP_ERR_INVALID_SIZE : ESP_FAIL;
        }
    }
    wv->position = frame;
    *got = frame;
    return ESP_OK;
}

static bool wv_probe(const uint8_t *head, size_t len)
{
    return len >= 4 && memcmp(head, "wvpk", 4) == 0;
}

static const struct aka_decoder_ops wv_ops = {
    .open = wv_open, .info = wv_info, .read = wv_read, .seek = wv_seek, .close = wv_close};

AKA_DECODER(wavpack, "wv", "audio/x-wavpack audio/wavpack", wv_probe, &wv_ops);
