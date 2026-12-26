// Which part of a decoded stream is the recording: without what the encoder put
// in front of it and behind it. Plain C, tested on the host.
#pragma once

#include <stdint.h>

#include "aka_codec.h"

typedef struct {
    uint64_t first; // source frame where the sound starts
    uint64_t end;   // where it stops, 0: with the stream
} aka_player_trim_t;

// `hint` is the file extension or MIME type the track was opened with (NULL if
// unknown). An MP3's LAME tag does not count the delay of the decoder itself.
aka_player_trim_t aka_player_trim(const aka_codec_info_t *info, const char *hint);
