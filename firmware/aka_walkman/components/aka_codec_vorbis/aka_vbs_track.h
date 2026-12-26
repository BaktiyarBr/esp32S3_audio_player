// One audio track in a container, as a row of packets. Positions count the
// frames the codec produces from the start of the track, whatever the container
// counts in.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "aka_vbs_codec.h"
#include "esp_err.h"

#define AKA_VBS_NO_POSITION INT64_MIN

typedef struct {
    const uint8_t *data; // valid until the next call
    size_t len;
    bool end;              // there is no packet: the track is over
    int64_t position;      // of its first frame, or AKA_VBS_NO_POSITION
    int64_t end_position;  // behind its last frame, or AKA_VBS_NO_POSITION
    bool last;             // of the stream: what reaches behind end_position is padding
    uint32_t discard;      // frames to drop from its end
} aka_vbs_packet_t;

typedef struct aka_vbs_track aka_vbs_track_t;

struct aka_vbs_track_ops {
    // ESP_ERR_INVALID_SIZE if the source ends before the track does, ESP_FAIL on
    // damage.
    esp_err_t (*next)(aka_vbs_track_t *track, aka_vbs_packet_t *packet);
    // Back to where decoding can start so that position `aim` or an earlier one
    // comes out first; `aim` below 0 is the start. *position is that of the
    // first frame to come, or AKA_VBS_NO_POSITION if a packet will tell.
    // The codec is only asked to measure; the caller resets it afterwards.
    esp_err_t (*seek)(aka_vbs_track_t *track, int64_t aim, int64_t *position);
    void (*close)(aka_vbs_track_t *track);
};

// The first member of every track.
struct aka_vbs_track {
    const struct aka_vbs_track_ops *ops;
    aka_vbs_codec_t *codec;  // made from the track's setup; closed by the track
    int64_t start;           // position of the first frame; below 0 drops frames
    uint64_t total_frames;   // 0 if unknown
    bool total_exact;        // nothing can come behind total_frames
    bool timed;              // packets carry timestamps and a seek relies on them
    uint32_t tick;           // frames in one step of those timestamps
};

// Reads the headers from the source's position and opens the codec.
esp_err_t aka_vbs_ogg_track_open(aka_src_t *src, aka_vbs_track_t **out);
esp_err_t aka_vbs_mkv_track_open(aka_src_t *src, aka_vbs_track_t **out);
