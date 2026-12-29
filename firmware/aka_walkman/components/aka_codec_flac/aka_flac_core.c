// The only file that sees the FLAC library: vendor/dr_flac.h 0.13.5, unmodified,
// from github.com/mackron/dr_libs commit 09e1d68. Its frame functions are
// internal, which is why the library is compiled into this file. The loop over
// the frames is here and not dr_flac's own, which skips damaged frames without a
// word. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_flac_core.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_WCHAR
#define DR_FLAC_NO_SIMD
#include "dr_flac.h"

#define TAG "codec"
#define BITS_MIN 4
#define FILE_CHANNELS_MAX 8 // the most a FLAC stream can have
#define SCRATCH_FRAMES 256
#define READ_BYTES_MAX 4 // the most the library takes from its buffer at once
#define FRAME_HEADER_BYTES_MAX 16
#define TAG_MAGIC_BYTES 3

struct aka_flac_core {
    drflac *flac;
    aka_src_t *src;
    uint64_t base;    // source position of "fLaC"
    int32_t *scratch; // SCRATCH_FRAMES of all channels; only with more than 2
    bool short_read;  // the source had less than was asked for
    bool read_failed;
    bool no_memory;
    bool ended; // no more frames until a seek or a restart
};

// int32_t is long on the ESP32 and drflac_int32 is int: the same 32 bits.
_Static_assert(sizeof(drflac_int32) == sizeof(int32_t), "samples are passed as they are");

static void current_frame_s32(aka_flac_core_t *core, size_t count, int32_t *out)
{
    drflac_read_pcm_frames_s32(core->flac, count, (drflac_int32 *)out);
}

// Big buffers belong in PSRAM; without it, anywhere will do.
static void *allocate(aka_flac_core_t *core, size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == NULL) {
        memory = heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
    }
    core->no_memory |= memory == NULL;
    return memory;
}

static void *on_malloc(size_t bytes, void *user)
{
    return allocate(user, bytes);
}

static void on_free(void *memory, void *user)
{
    (void)user;
    heap_caps_free(memory);
}

static size_t on_read(void *user, void *buffer, size_t len)
{
    aka_flac_core_t *core = user;
    size_t got = 0;
    if (aka_src_read_full(core->src, buffer, len, &got) != ESP_OK) {
        core->read_failed = true;
    }
    core->short_read |= got < len;
    return got;
}

static drflac_bool32 on_seek(void *user, int offset, drflac_seek_origin origin)
{
    aka_flac_core_t *core = user;
    int64_t from = (int64_t)core->base;
    if (origin == DRFLAC_SEEK_CUR) {
        from = (int64_t)core->src->tell(core->src);
    } else if (origin == DRFLAC_SEEK_END) {
        // On a source that cannot seek back, going there would use it up.
        from = core->src->size(core->src);
        if (!core->src->seekable || from < 0) {
            return DRFLAC_FALSE;
        }
    }
    if (from + offset < (int64_t)core->base) {
        return DRFLAC_FALSE;
    }
    const esp_err_t err = aka_src_seek_to(core->src, (uint64_t)(from + offset));
    core->short_read |= err == ESP_ERR_INVALID_SIZE;
    core->read_failed |= err == ESP_FAIL;
    return err == ESP_OK;
}

static drflac_bool32 on_tell(void *user, drflac_int64 *cursor)
{
    const aka_flac_core_t *core = user;
    *cursor = (drflac_int64)(core->src->tell(core->src) - core->base);
    return DRFLAC_TRUE;
}

// Bytes the library has read ahead of what it has used up.
static size_t buffered_bytes(const aka_flac_core_t *core)
{
    const drflac_bs *bits = &core->flac->bs;
    return DRFLAC_CACHE_L1_BITS_REMAINING(bits) / 8
           + DRFLAC_CACHE_L2_LINES_REMAINING(bits) * sizeof(bits->cacheL2[0])
           + bits->unalignedByteCount;
}

// Whether a failure to decode is the stream ending too early, not damage: the
// source has no more, and what is buffered is less than the largest single read.
static bool ran_out(const aka_flac_core_t *core)
{
    const int64_t size = core->src->size(core->src);
    const bool all_read = size < 0 ? core->short_read
                                   : core->src->tell(core->src) >= (uint64_t)size;
    return all_read && buffered_bytes(core) < READ_BYTES_MAX;
}

// The next byte, which stays unread. False at the end of the stream.
static bool peek_byte(aka_flac_core_t *core, uint8_t *byte)
{
    drflac_bs *bits = &core->flac->bs;
    if (DRFLAC_CACHE_L1_BITS_REMAINING(bits) == 0 && !drflac__reload_cache(bits)) {
        return false;
    }
    *byte = (uint8_t)(bits->cache >> (DRFLAC_CACHE_L1_SIZE_BITS(bits) - 8));
    return true;
}

// Behind the audio there may be an ID3v1 tag ("TAG") or an APE tag ("APETAGEX").
// A frame begins with 0xff, so a 'T' or an 'A' that starts neither is damage.
static esp_err_t check_tag(aka_flac_core_t *core)
{
    uint8_t magic[TAG_MAGIC_BYTES];
    for (size_t i = 0; i < sizeof(magic); i++) {
        if (!drflac__read_uint8(&core->flac->bs, 8, &magic[i])) {
            return core->read_failed ? ESP_FAIL : ESP_ERR_INVALID_SIZE;
        }
    }
    const bool tag = memcmp(magic, "TAG", sizeof(magic)) == 0
                     || memcmp(magic, "APE", sizeof(magic)) == 0;
    return tag ? ESP_OK : ESP_FAIL;
}

static esp_err_t open_error(const aka_flac_core_t *core)
{
    if (core->read_failed) {
        return ESP_FAIL;
    }
    if (core->no_memory) {
        return ESP_ERR_NO_MEM;
    }
    return core->short_read ? ESP_ERR_INVALID_SIZE : ESP_ERR_NOT_SUPPORTED;
}

// Checks what dr_flac accepted and allocates the rest of the buffers.
static esp_err_t prepare(aka_flac_core_t *core)
{
    const drflac *flac = core->flac;
    if (flac->sampleRate == 0 || flac->bitsPerSample < BITS_MIN
        || flac->maxBlockSizeInPCMFrames == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (flac->channels <= AKA_CODEC_CHANNELS_MAX) {
        return ESP_OK;
    }
    ESP_LOGW(TAG, "warn downmix channels=%u", (unsigned)flac->channels);
    core->scratch = allocate(core, SCRATCH_FRAMES * FILE_CHANNELS_MAX * sizeof(*core->scratch));
    return core->scratch != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t aka_flac_core_open(aka_src_t *src, aka_flac_core_t **out)
{
    aka_flac_core_t *core = calloc(1, sizeof(*core));
    if (core == NULL) {
        return ESP_ERR_NO_MEM;
    }
    core->src = src;
    core->base = src->tell(src);
    const drflac_allocation_callbacks memory = {
        .pUserData = core, .onMalloc = on_malloc, .onFree = on_free};
    core->flac = drflac_open(on_read, on_seek, on_tell, core, &memory);
    const esp_err_t err = core->flac == NULL ? open_error(core) : prepare(core);
    if (err != ESP_OK) {
        aka_flac_core_close(core);
        return err;
    }
    *out = core;
    return ESP_OK;
}

void aka_flac_core_info(const aka_flac_core_t *core, aka_codec_info_t *info)
{
    *info = (aka_codec_info_t){
        .sample_rate = core->flac->sampleRate,
        .bit_depth = core->flac->bitsPerSample,
        .channels = AKA_CODEC_CHANNELS_MAX,
        .total_frames = core->flac->totalPCMFrameCount,
    };
}

uint64_t aka_flac_core_position(const aka_flac_core_t *core)
{
    return core->flac->currentPCMFrame;
}

size_t aka_flac_core_pending(const aka_flac_core_t *core)
{
    return core->flac->currentFLACFrame.pcmFramesRemaining;
}

// Reads the header of the next frame and checks that it fits the stream.
static esp_err_t next_header(aka_flac_core_t *core, bool in_sequence, bool *end)
{
    drflac *flac = core->flac;
    drflac_frame_header *header = &flac->currentFLACFrame.header;
    uint8_t first_byte = 0;
    const bool empty = !peek_byte(core, &first_byte);
    if (empty || first_byte == 'T' || first_byte == 'A') {
        const esp_err_t err = !empty ? check_tag(core) : core->read_failed ? ESP_FAIL : ESP_OK;
        *end = err == ESP_OK;
        return err;
    }
    const uint64_t start = core->src->tell(core->src) - buffered_bytes(core);
    if (!drflac__read_next_flac_frame_header(&flac->bs, flac->bitsPerSample, header)) {
        // It searches to the end for a good header, so ran_out() alone does not
        // tell a header that was cut from one that is damaged.
        const bool cut = !core->read_failed && ran_out(core)
                         && core->src->tell(core->src) - start < FRAME_HEADER_BYTES_MAX;
        return cut ? ESP_ERR_INVALID_SIZE : ESP_FAIL;
    }
    // A larger block than declared would make dr_flac allocate while decoding.
    if (header->blockSizeInPCMFrames > flac->maxBlockSizeInPCMFrames
        || header->bitsPerSample != flac->bitsPerSample) {
        return ESP_FAIL;
    }
    drflac_uint64 first = 0;
    drflac__get_pcm_frame_range_of_current_flac_frame(flac, &first, NULL);
    return in_sequence && first != flac->currentPCMFrame ? ESP_FAIL : ESP_OK;
}

static esp_err_t next_frame(aka_flac_core_t *core, bool in_sequence, bool *end)
{
    const esp_err_t err = next_header(core, in_sequence, end);
    if (err != ESP_OK || *end) {
        return err;
    }
    const drflac_result result = drflac__decode_flac_frame(core->flac);
    if (result == DRFLAC_SUCCESS) {
        return ESP_OK;
    }
    if (result == DRFLAC_OUT_OF_MEMORY) {
        return ESP_ERR_NO_MEM;
    }
    const bool cut = result != DRFLAC_CRC_MISMATCH && !core->read_failed && ran_out(core);
    return cut ? ESP_ERR_INVALID_SIZE : ESP_FAIL;
}

esp_err_t aka_flac_core_next(aka_flac_core_t *core, bool in_sequence, bool *end)
{
    *end = core->ended;
    if (core->ended) { // a tag has been read into, so there is no looking again
        return ESP_OK;
    }
    const esp_err_t err = next_frame(core, in_sequence, end);
    core->ended = *end;
    if (err != ESP_OK || *end) {
        // Nothing of a failed frame may be reused by a later seek.
        memset(&core->flac->currentFLACFrame, 0, sizeof(core->flac->currentFLACFrame));
    }
    return err;
}

static void duplicate_mono(int32_t *samples, size_t frames)
{
    for (size_t i = frames; i-- > 0;) { // from the end, so that it works in place
        samples[2 * i + 1] = samples[i];
        samples[2 * i] = samples[i];
    }
}

static void take_first_two(aka_flac_core_t *core, int32_t *stereo, size_t count)
{
    const unsigned channels = core->flac->channels;
    size_t done = 0;
    while (done < count) {
        const size_t left = count - done;
        const size_t part = left < SCRATCH_FRAMES ? left : SCRATCH_FRAMES;
        current_frame_s32(core, part, core->scratch);
        for (size_t i = 0; i < part; i++, done++) {
            stereo[2 * done] = core->scratch[i * channels];
            stereo[2 * done + 1] = core->scratch[i * channels + 1];
        }
    }
}

size_t aka_flac_core_take(aka_flac_core_t *core, int32_t *stereo, size_t max_frames)
{
    const size_t pending = aka_flac_core_pending(core);
    const size_t count = max_frames < pending ? max_frames : pending;
    if (count == 0) { // dr_flac would read on by itself
        return 0;
    }
    if (core->flac->channels > AKA_CODEC_CHANNELS_MAX) {
        take_first_two(core, stereo, count);
        return count;
    }
    current_frame_s32(core, count, stereo);
    if (core->flac->channels == 1) {
        duplicate_mono(stereo, count);
    }
    return count;
}

// dr_flac only searches a stream that declares its length. It takes from that no
// more than how far into the file to look, so the file size can stand in.
static bool search_without_length(aka_flac_core_t *core, uint64_t frame)
{
    drflac *flac = core->flac;
    const int64_t size = core->src->size(core->src);
    if (flac->totalPCMFrameCount != 0 || flac->seekpointCount != 0 || size < 0) {
        return false;
    }
    const uint64_t audio_bytes = (uint64_t)size - core->base - flac->firstFLACFramePosInBytes;
    flac->totalPCMFrameCount = audio_bytes * 8 / (flac->channels * flac->bitsPerSample);
    const bool found = drflac__seek_to_pcm_frame__binary_search(flac, frame);
    flac->totalPCMFrameCount = 0;
    if (found) {
        flac->currentPCMFrame = frame;
    }
    return found;
}

// dr_flac's seek steps over a frame that fails its checks without counting it,
// and then reports success from further on. The frame it stopped in tells.
static bool landed_on(const aka_flac_core_t *core, uint64_t frame)
{
    const drflac_frame_header *header = &core->flac->currentFLACFrame.header;
    if (header->blockSizeInPCMFrames == 0) { // none is held, as at the start
        return true;
    }
    drflac_uint64 first = 0;
    drflac__get_pcm_frame_range_of_current_flac_frame(core->flac, &first, NULL);
    return first + header->blockSizeInPCMFrames - aka_flac_core_pending(core) == frame;
}

// Goes to `frame` through every frame before it, which tells a cut from damage.
// Without a declared length the end of the stream is as far as a seek can go.
static esp_err_t walk_to(aka_flac_core_t *core, uint64_t frame)
{
    if (!drflac__seek_to_first_frame(core->flac)) {
        return core->read_failed ? ESP_FAIL : ESP_ERR_INVALID_SIZE;
    }
    for (;;) {
        const size_t pending = aka_flac_core_pending(core);
        const uint64_t ahead = frame - core->flac->currentPCMFrame;
        if (ahead <= pending) {
            current_frame_s32(core, (size_t)ahead, NULL);
            return ESP_OK;
        }
        current_frame_s32(core, pending, NULL);
        bool end = false;
        const esp_err_t err = aka_flac_core_next(core, true, &end);
        if (err != ESP_OK) {
            return err;
        }
        if (end) {
            return core->flac->totalPCMFrameCount == 0 ? ESP_OK : ESP_ERR_INVALID_SIZE;
        }
    }
}

esp_err_t aka_flac_core_seek(aka_flac_core_t *core, uint64_t frame)
{
    if (!core->src->seekable) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    core->ended = false;
    core->short_read = false;
    core->read_failed = false;
    // The SEEKTABLE if there is one, else a binary search over frame headers.
    const bool found = search_without_length(core, frame)
                       || drflac_seek_to_pcm_frame(core->flac, frame);
    if (found && landed_on(core, frame)) {
        return ESP_OK;
    }
    // dr_flac does not say why it failed, and walking the frames does.
    return walk_to(core, frame);
}

void aka_flac_core_restart(aka_flac_core_t *core)
{
    drflac__reset_cache(&core->flac->bs);
    memset(&core->flac->currentFLACFrame, 0, sizeof(core->flac->currentFLACFrame));
    core->short_read = false;
    core->read_failed = false;
    core->ended = false;
}

void aka_flac_core_close(aka_flac_core_t *core)
{
    if (core == NULL) {
        return;
    }
    drflac_close(core->flac);
    heap_caps_free(core->scratch);
    free(core);
}
