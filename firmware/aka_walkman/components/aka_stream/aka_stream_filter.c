// Plain C, tested on the host.
#include <string.h>

#include "aka_stream_filter.h"

static bool is(const char *type, const char *wanted)
{
    return strcmp(type, wanted) == 0;
}

static bool not_audio(const char *type)
{
    return strncmp(type, "text/", 5) == 0 || strncmp(type, "image/", 6) == 0
           || strncmp(type, "video/", 6) == 0 || is(type, "application/json")
           || is(type, "application/xml") || is(type, "audio/mp4")
           || is(type, "application/vnd.apple.mpegurl");
}

static aka_filter_mode_t mode_of(const char *type)
{
    if (is(type, "audio/mpeg") || is(type, "audio/mp3") || is(type, "audio/aac")
        || is(type, "audio/aacp")) {
        return AKA_FILTER_FRAMES; // which of the two, the frames tell
    }
    if (is(type, "audio/ogg") || is(type, "application/ogg") || is(type, "audio/opus")
        || is(type, "audio/vorbis")) {
        return AKA_FILTER_OGG;
    }
    return AKA_FILTER_SNIFF;
}

bool aka_filter_start(aka_filter_t *filter, const char *content_type)
{
    const char *type = content_type != NULL ? content_type : "";
    filter->mode = mode_of(type);
    filter->failed = not_audio(type);
    filter->wav = false;
    filter->checked = false;
    filter->given = false;
    filter->sniffed = 0;
    aka_frames_reset(&filter->frames);
    aka_ogg_reset(&filter->ogg);
    return !filter->failed;
}

typedef struct {
    aka_filter_t *filter;
    const aka_stream_sink_t *out;
} tap_t;

static void tap_data(void *ctx, const uint8_t *data, size_t len)
{
    tap_t *tap = ctx;
    tap->filter->given = true;
    tap->out->data(tap->out->ctx, data, len);
}

static void tap_boundary(void *ctx)
{
    tap_t *tap = ctx;
    tap->out->boundary(tap->out->ctx);
}

// The first bytes of a FLAC or WAV stream, or of one whose type is not said.
static bool starts_with(const aka_filter_t *filter, const char *magic)
{
    return memcmp(filter->sniff, magic, strlen(magic)) == 0;
}

static void route(aka_filter_t *filter, const uint8_t *data, size_t len,
                  const aka_stream_sink_t *out);

// Enough bytes are there to tell; they are then passed on themselves.
static void decide(aka_filter_t *filter, const aka_stream_sink_t *out)
{
    const bool flac = starts_with(filter, "fLaC");
    const bool wav = starts_with(filter, "RIFF") && memcmp(filter->sniff + 8, "WAVE", 4) == 0;
    if (filter->mode == AKA_FILTER_PASS) { // a new connection of one
        filter->failed = filter->wav ? !wav : !flac;
    } else if (flac || wav) {
        filter->mode = AKA_FILTER_PASS;
        filter->wav = wav;
    } else {
        filter->mode = starts_with(filter, "OggS") ? AKA_FILTER_OGG : AKA_FILTER_FRAMES;
    }
    filter->checked = true;
    if (!filter->failed) {
        route(filter, filter->sniff, filter->sniffed, out);
    }
    filter->sniffed = 0;
}

static void route(aka_filter_t *filter, const uint8_t *data, size_t len,
                  const aka_stream_sink_t *out)
{
    tap_t tap = {.filter = filter, .out = out};
    const aka_stream_sink_t sink = {.data = tap_data, .boundary = tap_boundary, .ctx = &tap};
    if (filter->mode == AKA_FILTER_FRAMES) {
        aka_frames_feed(&filter->frames, data, len, &sink);
        filter->failed = filter->frames.kind == AKA_FRAMES_NONE
                         && filter->frames.searched > AKA_FILTER_SEARCH_MAX;
    } else if (filter->mode == AKA_FILTER_OGG) {
        aka_ogg_feed(&filter->ogg, data, len, &sink);
        filter->failed =
            filter->ogg.pages == 0 && filter->ogg.searched > AKA_FILTER_SEARCH_MAX;
    } else if (len > 0) {
        tap_data(&tap, data, len);
    }
}

void aka_filter_feed(aka_filter_t *filter, const uint8_t *data, size_t len,
                     const aka_stream_sink_t *sink)
{
    const bool waiting = filter->mode == AKA_FILTER_SNIFF
                         || (filter->mode == AKA_FILTER_PASS && !filter->checked);
    if (filter->failed) {
        return;
    }
    if (waiting) {
        const size_t room = sizeof(filter->sniff) - filter->sniffed;
        const size_t take = len < room ? len : room;
        memcpy(filter->sniff + filter->sniffed, data, take);
        filter->sniffed += take;
        data += take;
        len -= take;
        if (filter->sniffed < sizeof(filter->sniff)) {
            return;
        }
        decide(filter, sink);
    }
    if (!filter->failed) {
        route(filter, data, len, sink);
    }
}

void aka_filter_restart(aka_filter_t *filter, const aka_stream_sink_t *sink)
{
    aka_frames_break(&filter->frames);
    aka_ogg_break(&filter->ogg);
    filter->sniffed = 0;
    filter->checked = false;
    if (filter->mode == AKA_FILTER_PASS && filter->given) {
        sink->boundary(sink->ctx); // its header comes again
    }
}

const char *aka_filter_hint(const aka_filter_t *filter)
{
    switch (filter->mode) {
    case AKA_FILTER_FRAMES:
        return filter->frames.kind == AKA_FRAMES_MP3   ? "mp3"
               : filter->frames.kind == AKA_FRAMES_AAC ? "aac"
                                                       : "";
    case AKA_FILTER_OGG: return "ogg";
    case AKA_FILTER_PASS: return filter->wav ? "wav" : "flac";
    default: return "";
    }
}

bool aka_filter_resumable(const aka_filter_t *filter)
{
    return filter->mode == AKA_FILTER_FRAMES;
}
