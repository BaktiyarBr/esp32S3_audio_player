// Plain C, tested on the host.
#include <string.h>

#include "aka_stream_frames.h"

#define MP3_HEADER 4
#define ADTS_HEADER 7
#define ID3_HEADER 10
#define ID3_FOOTER_FLAG 0x10

typedef struct {
    aka_frames_kind_t kind;
    size_t bytes;    // of the whole frame
    uint32_t format; // version, layer and rate; for AAC also the channels
} frame_t;

static bool mp3_frame(const uint8_t *h, frame_t *frame)
{
    // kbit/s for MPEG-1, then MPEG-2 and 2.5.
    static const uint16_t bitrates[2][15] = {
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
    };
    static const uint32_t rates[3] = {44100, 48000, 32000};
    const unsigned version = (h[1] >> 3) & 3; // 0: 2.5, 2: 2, 3: 1
    const unsigned layer = (h[1] >> 1) & 3;   // 1: layer III
    const unsigned bitrate = h[2] >> 4;
    const unsigned rate = (h[2] >> 2) & 3;
    if (h[0] != 0xff || (h[1] & 0xe0) != 0xe0 || version == 1 || layer != 1 || bitrate == 0
        || bitrate == 15 || rate == 3) {
        return false;
    }
    const bool mpeg1 = version == 3;
    const uint32_t hz = rates[rate] >> (mpeg1 ? 0 : version == 0 ? 2 : 1);
    const uint32_t per_8 = (mpeg1 ? 1152 : 576) / 8;
    *frame = (frame_t){
        .kind = AKA_FRAMES_MP3,
        .bytes = per_8 * bitrates[mpeg1 ? 0 : 1][bitrate] * 1000 / hz + ((h[2] >> 1) & 1),
        .format = (uint32_t)(h[1] & 0xfe) << 8 | (h[2] & 0x0c),
    };
    return true;
}

static bool adts_frame(const uint8_t *h, frame_t *frame)
{
    if (h[0] != 0xff || (h[1] & 0xf6) != 0xf0 || ((h[2] >> 2) & 0xf) >= 13) {
        return false;
    }
    const size_t bytes = (size_t)(h[3] & 3) << 11 | (size_t)h[4] << 3 | h[5] >> 5;
    const size_t header = ADTS_HEADER + ((h[1] & 1) ? 0 : 2);
    *frame = (frame_t){
        .kind = AKA_FRAMES_AAC,
        .bytes = bytes,
        // Profile and rate, then the channel configuration.
        .format = (uint32_t)(h[2] & 0xfd) << 8 | (h[3] & 0xc0),
    };
    return bytes > header;
}

// A frame header at `h`, which holds at least ADTS_HEADER bytes, of the wanted
// kind (AKA_FRAMES_NONE: either).
static bool header_at(const uint8_t *h, aka_frames_kind_t kind, frame_t *frame)
{
    if (kind != AKA_FRAMES_AAC && mp3_frame(h, frame)) {
        return true;
    }
    return kind != AKA_FRAMES_MP3 && adts_frame(h, frame);
}

void aka_frames_reset(aka_frames_t *frames)
{
    frames->kind = AKA_FRAMES_NONE;
    frames->format = 0;
    frames->synced = false;
    frames->len = 0;
    frames->tag_left = 0;
    frames->searched = 0;
}

void aka_frames_break(aka_frames_t *frames)
{
    frames->synced = false;
    frames->len = 0;
    frames->tag_left = 0;
}

// The bytes of an ID3v2 tag that starts at `at`, or 0.
static size_t id3_bytes(const uint8_t *at)
{
    if (memcmp(at, "ID3", 3) != 0 || at[3] == 0xff || ((at[6] | at[7] | at[8] | at[9]) & 0x80)) {
        return 0;
    }
    const size_t size = (size_t)at[6] << 21 | (size_t)at[7] << 14 | (size_t)at[8] << 7 | at[9];
    return ID3_HEADER + size + ((at[5] & ID3_FOOTER_FLAG) ? ID3_HEADER : 0);
}

static void give(aka_frames_t *frames, const uint8_t *at, const frame_t *frame,
                 const aka_stream_sink_t *sink)
{
    if (frames->kind != AKA_FRAMES_NONE && frames->format != frame->format) {
        sink->boundary(sink->ctx);
    }
    frames->kind = frame->kind;
    frames->format = frame->format;
    frames->synced = true;
    frames->searched = 0;
    sink->data(sink->ctx, at, frame->bytes);
}

// Takes one step at `at`, with `left` bytes there. Returns the bytes used, 0 if
// more are needed.
static size_t step(aka_frames_t *frames, const uint8_t *at, size_t left,
                   const aka_stream_sink_t *sink)
{
    if (left < ID3_HEADER) {
        return 0;
    }
    frame_t frame;
    if (header_at(at, frames->synced ? frames->kind : AKA_FRAMES_NONE, &frame)) {
        if (left < frame.bytes) {
            return 0;
        }
        if (frames->synced) {
            give(frames, at, &frame, sink);
            return frame.bytes;
        }
        // Found by searching: only two in a row are believed.
        if (left < frame.bytes + ADTS_HEADER) {
            return 0;
        }
        frame_t next;
        if (header_at(at + frame.bytes, frame.kind, &next) && next.format == frame.format) {
            give(frames, at, &frame, sink);
            return frame.bytes;
        }
    }
    const size_t tag = id3_bytes(at);
    if (tag > 0) {
        frames->tag_left = tag;
        return 0;
    }
    frames->synced = false;
    frames->searched++;
    return 1;
}

// Passes over as much of an ID3 tag as is held. Returns what was used.
static size_t skip_tag(aka_frames_t *frames, size_t left)
{
    const size_t take = frames->tag_left < left ? frames->tag_left : left;
    frames->tag_left -= take;
    return take;
}

static void process(aka_frames_t *frames, const aka_stream_sink_t *sink)
{
    size_t at = 0;
    for (;;) {
        if (frames->tag_left > 0) {
            at += skip_tag(frames, frames->len - at);
            if (frames->tag_left > 0) {
                break;
            }
        }
        const size_t used = step(frames, frames->held + at, frames->len - at, sink);
        at += used;
        if (used == 0 && frames->tag_left == 0) {
            break;
        }
    }
    frames->len -= at;
    memmove(frames->held, frames->held + at, frames->len);
}

void aka_frames_feed(aka_frames_t *frames, const uint8_t *data, size_t len,
                     const aka_stream_sink_t *sink)
{
    while (len > 0) {
        const size_t room = sizeof(frames->held) - frames->len;
        const size_t take = len < room ? len : room;
        memcpy(frames->held + frames->len, data, take);
        frames->len += take;
        data += take;
        len -= take;
        process(frames, sink);
        if (frames->len == sizeof(frames->held)) {
            frames->len = 0; // cannot happen: every frame fits
            frames->synced = false;
        }
    }
}
