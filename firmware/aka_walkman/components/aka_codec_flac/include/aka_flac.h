// FLAC frames that arrive one at a time, as a container such as Matroska holds
// them. Whole .flac files need nothing from here: aka_codec.h opens them.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "aka_codec.h"

typedef struct aka_flac_frames aka_flac_frames_t;

// `header` is "fLaC" followed by the metadata blocks, which is the CodecPrivate
// of a Matroska FLAC track. It is not referenced after the call. Errors are those
// of aka_codec.h. Needs about 5 KB of stack.
esp_err_t aka_flac_frames_open(const uint8_t *header, size_t len, aka_flac_frames_t **out);

// The stream of the header. Always 2 channels: mono is duplicated, further
// channels are dropped.
void aka_flac_frames_info(const aka_flac_frames_t *frames, aka_codec_info_t *info);

// Decodes one whole FLAC frame and replaces what was left of the one before.
// Frames may be skipped or repeated, as after a seek in the container. `frame`
// is not referenced after the call.
esp_err_t aka_flac_frames_decode(aka_flac_frames_t *frames, const uint8_t *frame, size_t len);

// Up to max_frames of the decoded frame as interleaved stereo, left-aligned
// 32-bit samples. 0 when it has all been read.
size_t aka_flac_frames_read(aka_flac_frames_t *frames, int32_t *stereo, size_t max_frames);

// NULL is allowed.
void aka_flac_frames_close(aka_flac_frames_t *frames);
