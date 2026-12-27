// Finds MP3 (layer III) and ADTS AAC frames in a byte stream that may start or
// break anywhere, and hands out whole frames only. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream_sink.h"

#define AKA_FRAMES_HELD_MAX (16 * 1024) // the largest ADTS frame and the next header

typedef enum {
    AKA_FRAMES_NONE, // not found yet
    AKA_FRAMES_MP3,
    AKA_FRAMES_AAC,
} aka_frames_kind_t;

typedef struct {
    aka_frames_kind_t kind; // of the stream, once found
    uint32_t format;        // the header bits that a decoder cannot see change
    bool synced;
    size_t len;             // bytes held
    size_t tag_left;        // of an ID3v2 tag that is being passed over
    size_t searched;        // bytes dropped since the last frame
    uint8_t held[AKA_FRAMES_HELD_MAX];
} aka_frames_t;

void aka_frames_reset(aka_frames_t *frames);
// The connection broke: what is held is half a frame.
void aka_frames_break(aka_frames_t *frames);

// Calls sink->boundary() before the first frame of another format.
void aka_frames_feed(aka_frames_t *frames, const uint8_t *data, size_t len,
                     const aka_stream_sink_t *sink);
