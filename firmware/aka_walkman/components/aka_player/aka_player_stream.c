// Plain C, tested on the host.
#include "aka_audio.h"
#include "aka_dsd.h"
#include "aka_player_port.h"
#include "aka_player_stream.h"
#include "esp_heap_caps.h"

#define MS_PER_SECOND 1000
#define START_FRACTION 10 // of a second: what the engine buffers before it starts
#define CHUNK_BYTES (AKA_PLAYER_CHUNK_FRAMES * AKA_CODEC_CHANNELS_MAX * sizeof(int32_t))

// What one track has in the output, to know where in it the listener is.
typedef struct {
    uint64_t pushed;   // frames put into the ring buffer
    uint64_t consumed; // source frames they stand for
    uint64_t base_out; // the engine's frames_out at the start
    uint32_t base_ms;
    uint32_t rate;
} span_t;

// Used by the player task only.
static struct {
    int32_t *chunk;  // decoded
    int32_t *shaped; // what the transform made of it
    aka_player_transform_fn transform;
    void *transform_ctx;
    aka_player_track_t *track;
    const int32_t *pending; // frames that have not fitted yet,
    size_t pending_frames;
    size_t pending_source; // and the source frames they stand for
    bool decoded;          // the track has nothing more
    bool drained;          // and neither has the transform
    span_t span;           // of the track being decoded
    span_t before;         // and of the one still heard, while joined
    bool joined;
} stream;

esp_err_t aka_player_stream_init(void)
{
    if (stream.chunk != NULL) {
        return ESP_OK;
    }
    // Internal memory is what makes the decode fast; PSRAM will do.
    stream.chunk = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (stream.chunk == NULL) {
        stream.chunk = heap_caps_malloc(CHUNK_BYTES, MALLOC_CAP_DEFAULT);
    }
    return stream.chunk != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

static uint64_t frames_out(void)
{
    aka_audio_stats_t stats = {0};
    return aka_audio_stats(&stats) == ESP_OK ? stats.frames_out : 0;
}

// Decodes `track` next, its first frame `position_ms` in, at `base_out`.
static void start_span(aka_player_track_t *track, uint32_t position_ms, uint64_t base_out)
{
    stream.track = track;
    stream.pending_frames = 0;
    stream.pending_source = 0;
    stream.decoded = false;
    stream.drained = false;
    // In front of a DSD track the output gets DoP silence, which is not of it.
    const uint32_t rate = track->info.sample_rate;
    const uint32_t lead = aka_player_is_dsd(&track->info) ? aka_dsd_lead_frames(rate) : 0;
    stream.span = (span_t){.base_out = base_out + lead, .base_ms = position_ms, .rate = rate};
}

void aka_player_stream_begin(aka_player_track_t *track, uint32_t position_ms)
{
    stream.joined = false;
    start_span(track, position_ms, frames_out());
}

void aka_player_stream_join(aka_player_track_t *track)
{
    stream.before = stream.span;
    stream.joined = true;
    start_span(track, 0, stream.span.base_out + stream.span.pushed);
}

bool aka_player_stream_join_heard(void)
{
    return stream.joined && frames_out() >= stream.span.base_out;
}

void aka_player_stream_hand_over(void)
{
    stream.joined = false;
}

esp_err_t aka_player_stream_set_transform(aka_player_transform_fn fn, void *ctx)
{
    if (fn != NULL && stream.shaped == NULL) {
        stream.shaped = aka_player_port_alloc((size_t)AKA_PLAYER_TRANSFORM_FRAMES
                                              * AKA_CODEC_CHANNELS_MAX * sizeof(int32_t));
        if (stream.shaped == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    stream.transform = fn;
    stream.transform_ctx = ctx;
    stream.drained = false;
    return ESP_OK;
}

// The transform is only ever given frames of the track being decoded.
const char *aka_player_transform_path(uint32_t *track)
{
    const aka_player_track_t *from = stream.track;
    if (track != NULL) {
        *track = from != NULL ? from->serial : 0;
    }
    return from != NULL && from->path[0] != '\0' ? from->path : NULL;
}

// The transform does maths on samples, so DSD goes past it: DoP words that are
// changed are noise.
static bool transformed(void)
{
    return stream.transform != NULL && !aka_player_is_dsd(&stream.track->info);
}

// Makes `n` decoded frames the pending block.
static void shape(size_t n)
{
    stream.pending_source = n;
    stream.pending = stream.chunk;
    stream.pending_frames = n;
    if (n > 0 && transformed()) {
        const size_t made = stream.transform(stream.transform_ctx, stream.chunk, n, stream.shaped,
                                             AKA_PLAYER_TRANSFORM_FRAMES);
        stream.pending = stream.shaped;
        stream.pending_frames = made < AKA_PLAYER_TRANSFORM_FRAMES ? made
                                                                   : AKA_PLAYER_TRANSFORM_FRAMES;
    }
}

// What the transform still holds at the end of the track.
static void drain_transform(void)
{
    stream.drained = true;
    if (!transformed()) {
        return;
    }
    const size_t made = stream.transform(stream.transform_ctx, stream.chunk, 0, stream.shaped,
                                         AKA_PLAYER_TRANSFORM_FRAMES);
    stream.pending = stream.shaped;
    stream.pending_frames = made < AKA_PLAYER_TRANSFORM_FRAMES ? made : AKA_PLAYER_TRANSFORM_FRAMES;
}

static void produce(esp_err_t *failed)
{
    if (stream.decoded) {
        drain_transform();
        return;
    }
    size_t got = 0;
    bool done = false;
    const esp_err_t err = aka_player_track_read(stream.track, stream.chunk, &got, &done);
    if (err != ESP_OK) {
        *failed = err;
        done = true;
    }
    stream.decoded = done;
    shape(got);
}

static uint32_t buffered_ms(void)
{
    aka_audio_stats_t stats = {0};
    return aka_audio_stats(&stats) == ESP_OK ? stats.buffered_ms : 0;
}

// false: the pending block did not go in. All of it goes in at once or none.
static bool push(aka_player_pump_t *why)
{
    if (stream.pending_frames > 0) {
        const uint32_t before = buffered_ms();
        const esp_err_t err = aka_player_output_write(stream.pending, stream.pending_frames);
        if (err != ESP_OK) {
            // A start of the output that fails keeps the frames and may report a
            // timeout too: only a timeout that took nothing means "full".
            const bool full = err == ESP_ERR_TIMEOUT && buffered_ms() <= before;
            *why = full ? AKA_PLAYER_PUMP_FULL : AKA_PLAYER_PUMP_STUCK;
            return false;
        }
        stream.span.pushed += stream.pending_frames;
        stream.pending_frames = 0;
    }
    stream.span.consumed += stream.pending_source;
    stream.pending_source = 0;
    return true;
}

aka_player_pump_t aka_player_stream_pump(esp_err_t *failed)
{
    *failed = ESP_OK;
    aka_player_pump_t why = AKA_PLAYER_PUMP_MORE;
    if (!push(&why)) {
        return why;
    }
    if (stream.decoded && (stream.drained || stream.transform == NULL)) {
        return AKA_PLAYER_PUMP_DONE;
    }
    produce(failed);
    return push(&why) ? AKA_PLAYER_PUMP_MORE : why;
}

aka_player_pump_t aka_player_stream_prefill(esp_err_t *failed)
{
    const uint64_t wanted = stream.track->info.sample_rate / START_FRACTION;
    esp_err_t damage = ESP_OK;
    aka_player_pump_t result = AKA_PLAYER_PUMP_MORE;
    while (result == AKA_PLAYER_PUMP_MORE && stream.span.pushed <= wanted) {
        esp_err_t now = ESP_OK;
        result = aka_player_stream_pump(&now);
        damage = damage == ESP_OK ? now : damage;
    }
    *failed = damage;
    return result;
}

uint32_t aka_player_stream_position_ms(void)
{
    const span_t *span = stream.joined ? &stream.before : &stream.span;
    if (span->rate == 0) {
        return 0;
    }
    const uint64_t out = frames_out();
    uint64_t heard = out > span->base_out ? out - span->base_out : 0;
    heard = heard < span->pushed ? heard : span->pushed;
    const uint64_t source = span->pushed > 0 ? heard * span->consumed / span->pushed : 0;
    const uint64_t ms = span->base_ms + source * MS_PER_SECOND / span->rate;
    return ms < UINT32_MAX ? (uint32_t)ms : UINT32_MAX;
}
