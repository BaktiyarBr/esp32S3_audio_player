#include "aka_uac_stream.h"

#include <string.h>

#define MS_PER_S 1000u
#define SMOOTHING 32 // steps, about as many milliseconds

static uint32_t frames_of(uint32_t rate, uint32_t ms)
{
    return (uint32_t)((uint64_t)rate * ms / MS_PER_S);
}

static uint32_t frame_bytes(const aka_uac_format_t *format)
{
    return 2u * format->subslot;
}

void aka_uac_stream_init(aka_uac_stream_t *stream, const aka_uac_port_t *port,
                         aka_uac_ring_t *ring)
{
    memset(stream, 0, sizeof(*stream));
    stream->port = port;
    stream->ring = ring;
}

void aka_uac_stream_stop(aka_uac_stream_t *stream)
{
    if (stream->phase == AKA_UAC_IDLE) {
        return;
    }
    stream->port->close(stream->port->ctx);
    stream->phase = AKA_UAC_IDLE;
    stream->level = 0;
}

static bool write_silence(aka_uac_stream_t *stream, uint32_t frames)
{
    memset(stream->samples, 0, sizeof(stream->samples));
    while (frames > 0) {
        const uint32_t n = frames < AKA_UAC_CHUNK_FRAMES ? frames : AKA_UAC_CHUNK_FRAMES;
        if (stream->port->write(stream->port->ctx, stream->samples, n) != ESP_OK) {
            return false;
        }
        stream->written += n;
        frames -= n;
    }
    return true;
}

// Opens the engine, fills it with silence while it is held, and lets the output
// start. That takes a while: what arrived meanwhile is dropped.
static bool start(aka_uac_stream_t *stream, const aka_uac_format_t *want)
{
    const aka_uac_port_t *port = stream->port;
    if (port->open(port->ctx, want->rate, want->bits) != ESP_OK) {
        return false;
    }
    stream->phase = AKA_UAC_PLAYING;
    stream->format = *want;
    stream->written = 0;
    stream->faded = 0;
    port->played(port->ctx, &stream->played_base, &stream->underruns_seen);
    if (port->pause(port->ctx, true) != ESP_OK
        || !write_silence(stream, frames_of(want->rate, AKA_UAC_TARGET_MS + AKA_UAC_DMA_MS))
        || port->pause(port->ctx, false) != ESP_OK) {
        aka_uac_stream_stop(stream);
        return false;
    }
    uint64_t played = 0;
    port->played(port->ctx, &played, &stream->underruns_seen);
    stream->level = frames_of(want->rate, AKA_UAC_TARGET_MS);
    stream->just_opened = true; // opening may have taken longer than IDLE_MS
    aka_uac_ring_clear(stream->ring);
    return true;
}

static uint32_t buffered_frames(const aka_uac_stream_t *stream, uint64_t played)
{
    const uint64_t out = played - stream->played_base;
    return out < stream->written ? (uint32_t)(stream->written - out) : 0;
}

// One chunk into the engine, or dropped when it already holds too much.
static void feed(aka_uac_stream_t *stream, size_t frames)
{
    const uint32_t rate = stream->format.rate;
    if (stream->level > frames_of(rate, AKA_UAC_MAX_MS)) {
        stream->overflows++;
        stream->level -= (uint32_t)frames < stream->level ? (uint32_t)frames : stream->level;
        return;
    }
    aka_uac_unpack(stream->raw, stream->samples, frames, stream->format.subslot);
    stream->faded = aka_uac_fade_in(stream->samples, frames, stream->faded,
                                    frames_of(rate, AKA_UAC_FADE_MS));
    if (stream->port->write(stream->port->ctx, stream->samples, frames) != ESP_OK) {
        aka_uac_stream_stop(stream); // closed by someone else: opened anew
        return;
    }
    stream->written += frames;
}

// Everything that has arrived. Returns whether there was anything.
static bool drain(aka_uac_stream_t *stream)
{
    const uint32_t size = frame_bytes(&stream->format);
    bool any = false;
    while (stream->phase != AKA_UAC_IDLE && aka_uac_ring_level(stream->ring) >= size) {
        const uint32_t bytes =
            aka_uac_ring_pop(stream->ring, stream->raw, AKA_UAC_CHUNK_FRAMES * size);
        // The host has changed the format since `want` was read: these bytes may
        // be of the new one, and read as the old they would be noise.
        if (aka_uac_ring_generation(stream->ring) != stream->format.generation) {
            aka_uac_stream_stop(stream);
            break;
        }
        feed(stream, bytes / size);
        any = true;
    }
    return any;
}

static void measure(aka_uac_stream_t *stream, uint32_t now_ms)
{
    uint64_t played = 0;
    uint32_t underruns = 0;
    stream->port->played(stream->port->ctx, &played, &underruns);
    const uint32_t level = buffered_frames(stream, played);
    stream->level = (uint32_t)((int32_t)stream->level
                               + ((int32_t)level - (int32_t)stream->level) / SMOOTHING);
    stream->underruns += underruns - stream->underruns_seen;
    stream->underruns_seen = underruns;
    stream->data_ms = now_ms;
}

static bool is_other(const aka_uac_format_t *open, const aka_uac_format_t *want)
{
    return want->generation != open->generation || want->rate != open->rate
           || want->bits != open->bits;
}

void aka_uac_stream_step(aka_uac_stream_t *stream, const aka_uac_format_t *want, uint32_t now_ms)
{
    if (stream->phase != AKA_UAC_IDLE && (!want->on || is_other(&stream->format, want))) {
        aka_uac_stream_stop(stream);
    }
    if (!want->on) {
        aka_uac_ring_clear(stream->ring);
        return;
    }
    if (stream->just_opened) {
        stream->just_opened = false;
        stream->data_ms = now_ms;
    }
    if (aka_uac_ring_level(stream->ring) == 0) {
        // Underruns of a stream that just ends are not counted.
        if (stream->phase != AKA_UAC_IDLE && now_ms - stream->data_ms >= AKA_UAC_IDLE_MS) {
            aka_uac_stream_stop(stream);
        }
        return;
    }
    if (stream->phase == AKA_UAC_IDLE) {
        if (!start(stream, want)) {
            aka_uac_ring_clear(stream->ring);
        }
        return;
    }
    if (drain(stream) && stream->phase != AKA_UAC_IDLE) {
        measure(stream, now_ms);
    }
}

int32_t aka_uac_stream_missing(const aka_uac_stream_t *stream)
{
    if (stream->phase != AKA_UAC_PLAYING) {
        return 0;
    }
    return (int32_t)frames_of(stream->format.rate, AKA_UAC_TARGET_MS) - (int32_t)stream->level;
}

aka_uac_stats_t aka_uac_stream_stats(const aka_uac_stream_t *stream)
{
    aka_uac_stats_t stats = {.underruns = stream->underruns, .overflows = stream->overflows};
    if (stream->phase != AKA_UAC_IDLE && stream->format.rate > 0) {
        stats.buffered_ms = (uint32_t)((uint64_t)stream->level * MS_PER_S / stream->format.rate);
        stats.latency_ms = stats.buffered_ms + AKA_UAC_DMA_MS + AKA_UAC_USB_MS;
    }
    return stats;
}
