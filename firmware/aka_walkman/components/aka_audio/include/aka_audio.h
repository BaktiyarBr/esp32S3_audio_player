// Audio output engine: PCM goes through a PSRAM ring buffer to the CS43131.
//
// Frames are stereo, two int32_t per frame (left, right), samples left-aligned
// in 32 bits whatever the bit depth is.
//
//   aka_audio_open(44100, 16, 2, 0);
//   aka_audio_write(frames, n, 1000);   // as often as needed
//   aka_audio_close();                  // plays the rest, then stops
//
// There is one stream and one writing task. The other calls may come from any
// task, but not from the process hook or a tap. Output starts once 100 ms are
// buffered (or on close), fades in over 10 ms and fades out over 20 ms before
// it stops.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

// No processing hook and no software fades, only the DAC mute. DoP needs it.
#define AKA_AUDIO_BITPERFECT 0x01u
// The frames are DoP (DSD over PCM); only with AKA_AUDIO_BITPERFECT. The I2S
// sink puts the DAC into DoP mode and sends DoP silence before it unmutes, after
// it mutes and whenever it has nothing else to send.
#define AKA_AUDIO_DOP 0x02u

#define AKA_AUDIO_CHANNELS 2
#define AKA_AUDIO_MAX_TAPS 4

typedef struct {
    uint64_t frames_out; // frames of the stream given to the output, since boot
    uint32_t underruns;  // since boot
    uint32_t buffered_ms;
} aka_audio_stats_t;

// An output other than I2S. open and close come from the task that controls the
// engine, write from the feed task, never at the same time.
typedef struct {
    esp_err_t (*open)(void *ctx, int rate, int bits);
    // Takes up to `n` frames, sets `*written`, and blocks for at most
    // `timeout_ms`. ESP_ERR_TIMEOUT if not all of them were taken in time.
    esp_err_t (*write)(void *ctx, const int32_t *frames, size_t n, size_t *written,
                       uint32_t timeout_ms);
    void (*close)(void *ctx);
    void *ctx;
} aka_audio_sink_t;

// Changes the block in place. Runs in the feed task: it must not block.
typedef void (*aka_audio_process_fn)(void *ctx, int32_t *frames, size_t n);
// Sees each output block. Runs in the feed task: it must not block or keep the
// pointer.
typedef void (*aka_audio_tap_fn)(void *ctx, const int32_t *frames, size_t n);

// Rates 44100, 48000, 88200, 96000, 176400 and 192000 Hz at 16, 24 or 32 bits,
// and 352800 Hz at 24 bits; 2 channels. Anything else returns
// ESP_ERR_INVALID_ARG and changes nothing. With a stream already open, a new
// format or new flags first play out what is buffered and stop the output.
// Also ends a pause.
esp_err_t aka_audio_open(int rate, int bits, int channels, uint32_t flags);

// Copies `n` frames into the ring buffer, waiting up to `timeout_ms` for room.
// Up to the size of the ring buffer a call takes all frames or none
// (ESP_ERR_TIMEOUT). ESP_ERR_INVALID_STATE while closed, and while close() or
// an open() with a new format plays out the stream. A failure to start the
// output is returned here; the frames stay buffered.
esp_err_t aka_audio_write(const int32_t *frames, size_t n, uint32_t timeout_ms);

// Stops with a fade-out and drops what is buffered. The stream stays open: the
// next write starts it again.
esp_err_t aka_audio_flush(void);

// Plays what is buffered (nothing while paused), stops and closes the stream.
// ESP_ERR_TIMEOUT if the output got stuck and was cut off.
esp_err_t aka_audio_close(void);

// Whether a stream is open. Opening another one over it takes it over, so who
// does not own it has to ask first.
bool aka_audio_is_open(void);

// Pause fades out and keeps the buffer, resume fades in again.
esp_err_t aka_audio_pause(bool pause);

esp_err_t aka_audio_stats(aka_audio_stats_t *stats);

// Fades out, mutes and stops the output, for power-off. The engine stays paused:
// aka_audio_pause(false), aka_audio_open or aka_audio_restart resume it.
esp_err_t aka_audio_quiesce(void);

// Reinitialises the DAC and I2S and continues from the ring buffer. After
// AKA_EVENT_AUDIO_FAULT. If the DAC cannot be set up again the output stays off,
// as after aka_audio_quiesce.
esp_err_t aka_audio_restart(void);

// One function on every block, between the ring buffer and the output. NULL
// removes it. Not called for a bit-perfect stream.
esp_err_t aka_audio_set_process(aka_audio_process_fn fn, void *ctx);

// Only for the process hook: the block in hand is the first after silence (a
// start, a resume, the end of an underrun) and gets the fade-in, so a change of
// the processing needs no ramp of its own.
bool aka_audio_block_fades_in(void);

// At most AKA_AUDIO_MAX_TAPS taps (ESP_ERR_NO_MEM beyond that). After remove
// returns the tap is not called again.
esp_err_t aka_audio_add_tap(aka_audio_tap_fn fn, void *ctx);
esp_err_t aka_audio_remove_tap(aka_audio_tap_fn fn, void *ctx);

// Replaces the I2S output; NULL restores it. During playback the engine fades
// out, switches and fades in. `sink` must stay valid until it is replaced.
esp_err_t aka_audio_set_sink(const aka_audio_sink_t *sink);
