// FLAC frames from a byte source: what the file decoder and the frame decoder
// share. Only aka_flac_core.c sees the FLAC library.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_codec.h"

typedef struct aka_flac_core aka_flac_core_t;

// Reads "fLaC" and the metadata blocks from the current position of `src`, which
// stays the caller's and must outlive the core. Buffers are allocated here and
// not again. Errors are those of aka_codec.h. Needs about 5 KB of stack.
esp_err_t aka_flac_core_open(aka_src_t *src, aka_flac_core_t **out);

// Always 2 channels: mono is duplicated, further channels are dropped.
void aka_flac_core_info(const aka_flac_core_t *core, aka_codec_info_t *info);

// The frame number, counted in samples, of the next one take() hands out.
uint64_t aka_flac_core_position(const aka_flac_core_t *core);

// Frames of the current FLAC frame that have not been taken yet.
size_t aka_flac_core_pending(const aka_flac_core_t *core);

// Decodes the next FLAC frame; only when nothing is pending. *end is set instead
// if there is none. `in_sequence` requires it to follow the one before, so that
// a lost frame is an error.
esp_err_t aka_flac_core_next(aka_flac_core_t *core, bool in_sequence, bool *end);

// Up to max_frames pending frames as interleaved stereo, left-aligned 32-bit.
size_t aka_flac_core_take(aka_flac_core_t *core, int32_t *stereo, size_t max_frames);

// To the exact frame, or without a declared length to the end if that comes
// first: position() tells. The source must be seekable.
esp_err_t aka_flac_core_seek(aka_flac_core_t *core, uint64_t frame);

// Drops what is buffered and pending, for a source whose contents were replaced.
void aka_flac_core_restart(aka_flac_core_t *core);

// NULL is allowed.
void aka_flac_core_close(aka_flac_core_t *core);
