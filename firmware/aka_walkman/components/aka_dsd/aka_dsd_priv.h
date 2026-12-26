// Shared inside aka_dsd.
#pragma once

#include <stddef.h>

#include "aka_dsd.h"

#define AKA_DSD_TAG "dsd"

// The DoP frames of one file, two left-aligned int32_t each: marker in the top
// byte, 16 DSD bits (oldest first) below it. The n-th frame that the stream hands
// out carries marker 0x05 if n is even and 0xFA if it is odd, so the markers go
// on alternating across a seek.
typedef struct aka_dsd_stream aka_dsd_stream_t;

// Parses the headers and logs why a file is refused, with the errors of
// aka_dsd_parse(). The source must stay open until close() and is not closed by
// it.
esp_err_t aka_dsd_stream_open(aka_src_t *src, aka_dsd_stream_t **out, const char **why);
const aka_dsd_info_t *aka_dsd_stream_info(const aka_dsd_stream_t *stream);
uint32_t aka_dsd_carrier_rate(const aka_dsd_info_t *info);
uint64_t aka_dsd_total_frames(const aka_dsd_info_t *info); // DoP frames

// Up to `max_frames`. ESP_OK with *got == 0 is the end; a truncated file ends
// with ESP_ERR_INVALID_SIZE instead. *got frames are valid with every result.
esp_err_t aka_dsd_stream_read(aka_dsd_stream_t *stream, int32_t *frames, size_t max_frames,
                              size_t *got);
// Any frame can be reached; past the end is the end.
esp_err_t aka_dsd_stream_seek(aka_dsd_stream_t *stream, uint64_t frame, uint64_t *got);
void aka_dsd_stream_close(aka_dsd_stream_t *stream);

// Frames of DoP silence, numbered from `first`.
void aka_dsd_fill_silence(int32_t *frames, size_t n, uint64_t first);
// Whether both channels of every frame carry the same marker and it alternates
// between 0x05 and 0xFA.
bool aka_dsd_markers_ok(const int32_t *frames, size_t n);

// DoP silence sent before the first and after the last frame of a file.
uint32_t aka_dsd_lead_frames(uint32_t carrier_rate);
// Stops at once, dropping what is buffered: mute, DoP off, engine closed.
esp_err_t aka_dsd_output_abort(void);

// The work of the `dsd` command, one file at a time. begin() opens the file and
// the output, run() plays it and closes everything. `*why` is as in
// aka_dsd_parse(), or "audio is busy". run() only after begin() returned ESP_OK.
esp_err_t aka_dsd_play_begin(const char *path, const char **why);
void aka_dsd_play_run(void);
// Instead of run(), if it cannot be run.
void aka_dsd_play_cancel(void);
