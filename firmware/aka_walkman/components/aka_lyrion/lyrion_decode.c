// The decoder task's work. Plain C, tested on the host.
#include "lyrion_decode.h"

#include <inttypes.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_codec.h"
#include "aka_dsd.h"
#include "esp_log.h"
#include "lyrion_source.h"

#define TAG "lyrion"
#define WRITE_WAIT_MS 100
#define IDLE_MS 20
#define DRAINED_MS 150         // what may be left when the output is closed
#define MP3_DECODER_DELAY 529  // what Layer III decoding adds to the encoder's delay

// Where a track starts in the output, in frames since it was opened.
typedef struct {
    uint32_t serial; // 0: none
    uint32_t rate;
    uint64_t start;
} mark_t;

// Shared by the two tasks, under the port's lock.
static struct {
    bool start_asked;
    uint32_t start_serial;
    lyrion_format_t start_format;
    bool stop_asked;
    bool stop_flush;
    bool paused;
    uint32_t skip_ms;
    // Written by the decoder task.
    lyrion_decode_t status; // without what get() works out
    bool audio_open;
    uint64_t base_out; // the engine's frames_out when the output was opened
    uint64_t pushed;   // frames written since then
    mark_t current;
    mark_t before;
} shared;

static atomic_bool aborting;

// The decoder task's own.
static struct {
    lyrion_ring_t *ring;
    int32_t *chunk;
    lyrion_source_t source;
    aka_codec_t *codec; // NULL with raw PCM
    lyrion_pcm_t pcm;
    bool active;
    unsigned channels;
    uint32_t rate;
    uint8_t bits;
    uint64_t position; // of the next decoded frame in the track
    uint64_t first;    // frames before this are dropped
    uint64_t end;      // and from this one on; 0: none
    size_t pending;    // frames of `chunk` not written yet
    size_t pending_at;
} work;

void lyrion_decode_init(lyrion_ring_t *ring, int32_t *chunk)
{
    memset(&shared, 0, sizeof(shared));
    memset(&work, 0, sizeof(work));
    atomic_store(&aborting, false);
    work.ring = ring;
    work.chunk = chunk;
}

void lyrion_decode_ask_start(uint32_t serial, const lyrion_format_t *format)
{
    lyrion_decode_port_lock();
    shared.start_asked = true;
    shared.start_serial = serial;
    shared.start_format = *format;
    shared.status.serial = serial;
    shared.status.opened = false;
    shared.status.done = false;
    shared.status.error = LYRION_DECODE_OK;
    lyrion_decode_port_unlock();
}

void lyrion_decode_ask_stop(bool flush)
{
    atomic_store(&aborting, true);
    lyrion_decode_port_lock();
    shared.stop_asked = true;
    shared.stop_flush = flush;
    shared.start_asked = false;
    shared.paused = false;
    shared.skip_ms = 0;
    lyrion_decode_port_unlock();
}

bool lyrion_decode_stopped(void)
{
    lyrion_decode_port_lock();
    const bool stopped = !shared.stop_asked;
    lyrion_decode_port_unlock();
    return stopped;
}

void lyrion_decode_ask_pause(bool on)
{
    lyrion_decode_port_lock();
    shared.paused = on;
    const bool open = shared.audio_open;
    lyrion_decode_port_unlock();
    if (open) { // may come from any task
        const esp_err_t err = aka_audio_pause(on);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(err));
        }
    }
}

void lyrion_decode_ask_skip(uint32_t ms)
{
    lyrion_decode_port_lock();
    shared.skip_ms += ms;
    lyrion_decode_port_unlock();
}

void lyrion_decode_get(lyrion_decode_t *out)
{
    aka_audio_stats_t stats = {0};
    aka_audio_stats(&stats);
    lyrion_decode_port_lock();
    *out = shared.status;
    uint64_t heard = shared.pushed;
    if (shared.audio_open) {
        const uint64_t given = stats.frames_out - shared.base_out;
        heard = given < heard ? given : heard;
    }
    mark_t mark = heard > shared.current.start ? shared.current : shared.before;
    out->heard_serial = mark.serial;
    if (mark.serial != 0 && mark.rate != 0 && heard > mark.start) {
        out->elapsed_ms = (uint32_t)((heard - mark.start) * 1000 / mark.rate);
    }
    out->buffered_ms = shared.audio_open ? stats.buffered_ms : 0;
    out->drained = !shared.audio_open || (stats.buffered_ms == 0 && !shared.paused);
    out->underruns = stats.underruns;
    lyrion_decode_port_unlock();
}

static void close_codec(void)
{
    aka_codec_close(work.codec); // NULL is allowed
    work.codec = NULL;
    work.active = false;
    work.pending = 0;
}

static void finish(lyrion_decode_error_t error)
{
    close_codec();
    lyrion_decode_port_lock();
    shared.status.done = true;
    shared.status.error = error;
    lyrion_decode_port_unlock();
}

static void do_stop(bool flush)
{
    close_codec();
    lyrion_decode_port_lock();
    const bool open = shared.audio_open;
    shared.audio_open = false;
    shared.pushed = 0;
    shared.current = (mark_t){0};
    shared.before = (mark_t){0};
    shared.status = (lyrion_decode_t){.serial = shared.status.serial};
    lyrion_decode_port_unlock();
    // Without `flush` the output is someone else's by now: hands off.
    if (open && flush) {
        esp_err_t err = aka_audio_flush();
        if (err == ESP_OK) {
            err = aka_audio_close();
        }
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "close rc=%s", esp_err_to_name(err));
        }
    }
    atomic_store(&aborting, false);
    lyrion_decode_port_lock();
    shared.stop_asked = false;
    lyrion_decode_port_unlock();
}

static lyrion_decode_error_t error_of(esp_err_t err)
{
    if (err == ESP_ERR_NO_MEM) {
        return LYRION_DECODE_NO_MEMORY;
    }
    return err == ESP_ERR_NOT_SUPPORTED || err == ESP_ERR_INVALID_ARG ? LYRION_DECODE_UNSUPPORTED
                                                                      : LYRION_DECODE_DAMAGED;
}

static const char *hint_of(const lyrion_format_t *format)
{
    switch (format->format) {
    case 'f': return format->pcm_size == 'o' ? "ogg" : "flac"; // 'o': FLAC in Ogg
    case 'm': return "mp3";
    case 'a': return "aac";
    case 'o':
    case 'u': return "ogg";
    case 'p': return "wav";
    default: return NULL;
    }
}

// Opens the decoder, or notes the raw PCM parameters; sets the trim.
static esp_err_t open_stream(const lyrion_format_t *format, aka_codec_info_t *info)
{
    lyrion_source_init(&work.source, work.ring, &aborting);
    const char *hint = hint_of(format);
    if (hint == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (format->format == 'p' && !lyrion_source_has_header(&work.source)) {
        if (!lyrion_pcm_parse(format, &work.pcm)) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        *info = (aka_codec_info_t){.sample_rate = work.pcm.rate,
                                   .bit_depth = (uint8_t)(work.pcm.bytes * 8),
                                   .channels = 2}; // as lyrion_pcm_read() gives them
        work.first = 0;
        work.end = 0;
        return ESP_OK;
    }
    const esp_err_t err = aka_codec_open_src(&work.source.src, hint, &work.codec);
    if (err != ESP_OK) {
        return err;
    }
    *info = *aka_codec_info(work.codec);
    uint64_t lead = info->encoder_delay;
    uint64_t tail = info->encoder_padding;
    if (format->format == 'm') {
        const uint64_t late = tail < MP3_DECODER_DELAY ? tail : MP3_DECODER_DELAY;
        lead += late;
        tail -= late;
    }
    const bool sane = info->total_frames == 0 || lead + tail < info->total_frames;
    work.first = sane ? lead : 0;
    work.end = sane && tail > 0 && info->total_frames > 0 ? info->total_frames - tail : 0;
    return ESP_OK;
}

// The output just opened takes the pause as it is asked for now: it may have
// changed while the output was on its way.
static void match_pause(void)
{
    for (bool applied = false;;) {
        lyrion_decode_port_lock();
        const bool wanted = shared.paused;
        lyrion_decode_port_unlock();
        if (wanted == applied) {
            return;
        }
        const esp_err_t err = aka_audio_pause(wanted);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(err));
            return;
        }
        applied = wanted;
    }
}

// The output in the track's format: left open if it is, so that there is no gap.
static esp_err_t open_output(uint32_t rate, uint8_t bits)
{
    lyrion_decode_port_lock();
    const bool open = shared.audio_open;
    lyrion_decode_port_unlock();
    if (open && rate == work.rate && bits == work.bits) {
        return ESP_OK;
    }
    // A new format waits here until the old one has been heard: inside the
    // engine that wait could not be cut short.
    while (open && !atomic_load(&aborting)) {
        aka_audio_stats_t left = {0};
        if (aka_audio_stats(&left) != ESP_OK || left.buffered_ms <= DRAINED_MS) {
            break;
        }
        lyrion_decode_port_sleep(IDLE_MS);
    }
    if (atomic_load(&aborting)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!open && aka_audio_is_open()) {
        return ESP_ERR_INVALID_STATE; // someone else's stream
    }
    esp_err_t err = aka_dsd_output_release(); // PCM into a DAC in DoP mode is noise
    if (err == ESP_OK) {
        // With another format open, what it holds is played out first.
        err = aka_audio_open((int)rate, bits, AKA_AUDIO_CHANNELS, 0);
    }
    if (err != ESP_OK) {
        return err;
    }
    work.rate = rate;
    work.bits = bits;
    aka_audio_stats_t stats = {0};
    aka_audio_stats(&stats);
    lyrion_decode_port_lock();
    shared.audio_open = true;
    shared.base_out = stats.frames_out;
    shared.pushed = 0;
    shared.current = (mark_t){0};
    shared.before = (mark_t){0};
    lyrion_decode_port_unlock();
    match_pause();
    return ESP_OK;
}

static void do_start(uint32_t serial, const lyrion_format_t *format)
{
    close_codec();
    aka_codec_info_t info = {0};
    esp_err_t err = open_stream(format, &info);
    if (atomic_load(&aborting)) {
        close_codec();
        return; // the stop that asked for it comes next
    }
    const uint8_t bits = info.bit_depth <= 16 ? 16 : info.bit_depth <= 24 ? 24 : 32;
    if (err == ESP_OK) {
        err = open_output(info.sample_rate, bits);
    }
    if (atomic_load(&aborting)) {
        close_codec();
        return;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open format=%c rc=%s", format->format, esp_err_to_name(err));
        finish(error_of(err));
        return;
    }
    work.channels = info.channels;
    work.position = 0;
    work.pending = 0;
    work.active = true;
    const uint64_t frames = work.end > 0 ? work.end : info.total_frames;
    lyrion_decode_port_lock();
    shared.status.opened = true;
    shared.status.rate = info.sample_rate;
    shared.status.bits = bits;
    shared.status.duration_ms = frames > work.first
                                    ? (uint32_t)((frames - work.first) * 1000 / info.sample_rate)
                                    : 0;
    shared.before = shared.current;
    shared.current = (mark_t){.serial = serial, .rate = info.sample_rate, .start = shared.pushed};
    lyrion_decode_port_unlock();
}

// Decoded frames of the codec, mono doubled; 0 at the end, -1 on damage.
static int decode(void)
{
    if (work.codec == NULL) {
        return lyrion_pcm_read(&work.source, &work.pcm, work.chunk, LYRION_CHUNK_FRAMES);
    }
    size_t got = 0;
    const esp_err_t err = aka_codec_read(work.codec, work.chunk, LYRION_CHUNK_FRAMES, &got);
    if (got == 0) {
        return err == ESP_OK ? 0 : -1;
    }
    if (work.channels == 1) {
        for (size_t i = got; i-- > 0;) {
            work.chunk[2 * i] = work.chunk[2 * i + 1] = work.chunk[i];
        }
    }
    return (int)got;
}

// What of the `got` frames is part of the track: drops the encoder's padding
// and what the server asked to skip.
static void trim(size_t got)
{
    lyrion_decode_port_lock();
    const uint32_t skip_ms = shared.skip_ms;
    shared.skip_ms = 0;
    lyrion_decode_port_unlock();
    if (skip_ms > 0) {
        const uint64_t from = work.position > work.first ? work.position : work.first;
        work.first = from + (uint64_t)skip_ms * work.rate / 1000;
    }
    const uint64_t start = work.position;
    const uint64_t stop = start + got;
    work.position = stop;
    const uint64_t from = start > work.first ? start : work.first;
    const uint64_t to = work.end > 0 && stop > work.end ? work.end : stop;
    work.pending = to > from ? (size_t)(to - from) : 0;
    work.pending_at = work.pending > 0 ? (size_t)(from - start) : 0;
}

static uint32_t pump(void)
{
    if (work.pending == 0) {
        const int got = decode();
        if (atomic_load(&aborting)) {
            return 0;
        }
        if (got <= 0) {
            if (got < 0) {
                ESP_LOGW(TAG, "stream damaged");
            }
            finish(got < 0 ? LYRION_DECODE_DAMAGED : LYRION_DECODE_OK);
            return 0;
        }
        trim((size_t)got);
        return 0;
    }
    const esp_err_t err = aka_audio_write(work.chunk + 2 * work.pending_at, work.pending,
                                          WRITE_WAIT_MS);
    if (err == ESP_ERR_TIMEOUT) {
        return 1; // the ring buffer is full
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "write rc=%s", esp_err_to_name(err));
        finish(LYRION_DECODE_DAMAGED);
        return 0;
    }
    lyrion_decode_port_lock();
    shared.pushed += work.pending;
    lyrion_decode_port_unlock();
    work.pending = 0;
    return 1; // lets the core's idle task run while the buffer fills
}

// Nothing to decode: once the output is nearly empty it is closed, which plays
// the rest. Not while paused: closing then would drop it.
static uint32_t drain(void)
{
    aka_audio_stats_t stats = {0};
    aka_audio_stats(&stats);
    lyrion_decode_port_lock();
    const bool close = shared.audio_open && shared.status.done && !shared.paused
                       && stats.buffered_ms <= DRAINED_MS;
    lyrion_decode_port_unlock();
    if (close) {
        const esp_err_t err = aka_audio_close();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "close rc=%s", esp_err_to_name(err));
        }
        lyrion_decode_port_lock();
        shared.audio_open = false;
        lyrion_decode_port_unlock();
    }
    return IDLE_MS;
}

uint32_t lyrion_decode_step(void)
{
    lyrion_decode_port_lock();
    const bool stop = shared.stop_asked;
    const bool flush = shared.stop_flush;
    const bool start = !stop && shared.start_asked;
    const uint32_t serial = shared.start_serial;
    const lyrion_format_t format = shared.start_format;
    shared.start_asked = start ? false : shared.start_asked;
    lyrion_decode_port_unlock();
    if (stop) {
        do_stop(flush);
        return 0;
    }
    if (start) {
        do_start(serial, &format);
        return 0;
    }
    return work.active ? pump() : drain();
}
