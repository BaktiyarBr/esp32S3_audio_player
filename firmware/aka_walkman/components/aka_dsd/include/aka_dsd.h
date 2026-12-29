// DSD files (DSF and DFF), stereo DSD64 and DSD128, played as DSD-over-PCM
// (DoP): 16 DSD bits per channel in each 24-bit word, at DSD rate / 16.
//
// The files are also a decoder of aka_codec. Its frames are DoP words, not PCM,
// which it says with a bit depth of AKA_DSD_SOURCE_BITS. They only sound right
// if they reach the DAC unchanged and in DoP mode, so a player sends them like
// this:
//
//   const aka_codec_info_t *info = aka_codec_info(codec);
//   if (info->bit_depth == AKA_DSD_SOURCE_BITS) {
//       aka_dsd_output_prepare(info->sample_rate);  // instead of aka_audio_open
//       aka_dsd_output_write(frames, n, timeout);   // as decoded
//       aka_dsd_output_finish();                    // instead of aka_audio_close
//   }
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_src.h"
#include "esp_err.h"

#define AKA_DSD_CHANNELS 2
#define AKA_DSD_RATE_64 2822400u
#define AKA_DSD_RATE_128 5644800u
#define AKA_DSD_BITS_PER_FRAME 16 // DSD bits per channel in one DoP frame
#define AKA_DSD_SOURCE_BITS 1     // the decoder's bit depth

typedef enum { AKA_DSD_DSF, AKA_DSD_DFF } aka_dsd_format_t;

typedef struct {
    aka_dsd_format_t format;
    uint32_t dsd_rate; // AKA_DSD_RATE_64 or AKA_DSD_RATE_128
    uint8_t channels;
    uint64_t sample_frames; // DSD samples per channel that the file holds
    uint64_t data_offset;   // of the sound data, in bytes
    bool truncated;         // the file holds less than its header declares
} aka_dsd_info_t;

// Reads the headers from the start of the stream. ESP_ERR_NOT_SUPPORTED if it is
// no DSD file or one that cannot be played, ESP_ERR_INVALID_SIZE if it ends in
// its headers, ESP_FAIL on a read error. `*why` is "unsupported rate",
// "DST unsupported" or "unsupported channels" if that is the reason, else NULL.
esp_err_t aka_dsd_parse(aka_src_t *src, aka_dsd_info_t *info, const char **why);

// Opens the audio engine bit-perfect at the carrier rate, 176400 or 352800, and
// puts the DAC in DoP mode while it is muted. ESP_ERR_INVALID_STATE if a stream
// is already open or the DAC is off. Volume is whatever the DAC is set to.
esp_err_t aka_dsd_output_open(uint32_t carrier_rate);

// Plays what is buffered, mutes, closes the engine and returns the DAC to PCM.
// `frames_written` is how many DoP frames were written since the open. The DAC
// is left muted, as the engine leaves it.
esp_err_t aka_dsd_output_close(uint64_t frames_written);

// DoP silence sent before the first and after the last frame of a file.
uint32_t aka_dsd_lead_frames(uint32_t carrier_rate);
// Stops at once, dropping what is buffered: mute, DoP off, engine closed.
esp_err_t aka_dsd_output_abort(void);

// ---------------- for a player that pauses and seeks ----------------
//
// prepare() instead of open(), then write() instead of aka_audio_write(), and
// finish() or abort() at the end. All from one task, like the two above.

// As open(), but nothing is sent and the DAC stays muted until the first write.
esp_err_t aka_dsd_output_prepare(uint32_t carrier_rate);
// The first one after prepare() or flush() sends DoP silence in front of the
// frames and unmutes once the DAC receives it. Errors as aka_audio_write(),
// ESP_FAIL if that start fails.
esp_err_t aka_dsd_output_write(const int32_t *frames, size_t n, uint32_t timeout_ms);
// aka_audio_pause() for a DoP stream: mutes first. A resume that fails leaves it
// paused.
esp_err_t aka_dsd_output_pause(bool pause);
// Drops what is buffered, muted, for a seek. The stream stays in DoP mode.
esp_err_t aka_dsd_output_flush(void);
// close(), or abort() if there is nothing to play out.
esp_err_t aka_dsd_output_finish(void);
// To call before PCM is opened: if DoP could not be switched off, tries again.
// Anything but ESP_OK means that the DAC must not be given PCM.
esp_err_t aka_dsd_output_release(void);
