// Parts of the engine that only this component and its tests use.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_audio.h"

#define AUDIO_FRAME_BYTES (AKA_AUDIO_CHANNELS * sizeof(int32_t))
#define AUDIO_BLOCK_FRAMES 480
#define AUDIO_START_MS 100 // buffered before the output starts
#define AUDIO_FADE_IN_MS 10
#define AUDIO_FADE_OUT_MS 20

// ---------------- ring buffer: one writer, one reader ----------------
// The positions count frames and only grow. Writer and reader may copy at the
// same time; the positions are read and written with the state lock held.
typedef struct {
    int32_t *data;
    size_t capacity; // frames
    uint64_t head;   // written
    uint64_t tail;   // read
} audio_ring_t;

void audio_ring_copy_in(audio_ring_t *ring, uint64_t at, const int32_t *frames, size_t n);
void audio_ring_copy_out(const audio_ring_t *ring, uint64_t at, int32_t *frames, size_t n);

// ---------------- engine state ----------------
typedef enum {
    AUDIO_REQ_NONE,
    AUDIO_REQ_DRAIN, // play out the ring, fade out, stop
    AUDIO_REQ_STOP,  // fade out now, stop, keep the rest
    AUDIO_REQ_ABORT, // stop without writing anything more
} audio_request_t;

typedef struct {
    audio_ring_t ring;
    // The stream. Written only with the control lock held.
    bool initialised;
    bool open;
    bool paused;
    bool draining; // close() or a new format: no more writes
    int rate;
    int bits;
    uint32_t flags;
    // The output. `active` is set by the control side and cleared by the feed.
    bool active;
    audio_request_t request;
    bool starved;
    bool clock_fault; // one fault event per stall
    uint32_t last_progress_ms;
    uint64_t frames_out;
    uint32_t underruns;
} audio_state_t;

extern audio_state_t audio_state; // fields are read and written under the state lock

// The formats of aka_audio_open.
bool audio_format_supported(int rate, int bits);

// Allocates the ring buffer and creates the tasks. `ring_bytes` of PSRAM.
esp_err_t audio_engine_init(size_t ring_bytes);
// One turn of the feed task while the output is active. Returns false when
// there is nothing to do until the next wake.
bool audio_feed_step(void);
// Called with the control lock held, before the output starts.
void audio_feed_reset(void);
// The sink in use. Changed only while the output is stopped.
const aka_audio_sink_t *audio_current_sink(void);
size_t audio_buffered_frames(void); // takes the state lock

// ---------------- process hook and taps ----------------
void audio_hooks_process(int32_t *frames, size_t n);
void audio_hooks_taps(const int32_t *frames, size_t n);
// The built-in CRC tap (CONFIG_AKA_AUDIO_TAP): sees the frames before the
// fades. Reset when a stream opens or changes format, logged when it closes or
// before such a change.
void audio_crc_reset(void);
void audio_crc_add(const int32_t *frames, size_t n);
void audio_crc_report(void);

// ---------------- I2S sink ----------------
extern const aka_audio_sink_t audio_i2s_sink;
// The flags of the stream. Called while the output is stopped.
void audio_i2s_set_flags(uint32_t flags);
// DoP silence straight to the sink, at least `frames` of it. Only while the feed
// task is idle.
void audio_feed_dop_silence(size_t frames);

// ---------------- monitor ----------------
// Logs underruns and raises faults. Every 100 ms, from the monitor task.
void audio_monitor_step(uint32_t now_ms);

// ---------------- tone ----------------
// `channels` bit 0 = left, bit 1 = right. Writes frames first..first+n of a
// -12 dBFS sine.
void audio_tone_fill(int32_t *frames, size_t n, uint64_t first, int hz, int rate,
                     unsigned channels);
// Both run in their own task and fail with ESP_ERR_INVALID_STATE while one runs.
esp_err_t audio_tone_start(int hz, int rate, int bits, int seconds, unsigned channels);
esp_err_t audio_switch_test_start(void);
