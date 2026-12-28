// Puts decoded frames on the audio output at the time the server wants them
// heard. Plain C, tested on the host; one task only.
//
// Each frame has a target: our clock's time at which it is to be heard. The
// output is opened with silence up to the first target. From then on the frames
// follow each other; gaps in the stream become silence. What the output's tap
// tells says how late it really is, and that is taken back by resampling by at
// most 200 ppm, or in one step if it is more than 5 ms.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_snap_resample.h"
#include "esp_err.h"

// What the output holds behind its tap: aka_audio's DMA buffers
// (AKA_AUDIO_DMA_BUFFERS of AKA_AUDIO_DMA_FRAMES).
#define AKA_SNAP_OUTPUT_FRAMES (8 * 480)
#define AKA_SNAP_PPM_MAX 200
// Writes that can be queued: the ring holds a few seconds, at 20 ms or less each.
#define AKA_SNAP_SEGMENTS 4096

typedef struct {
    // Whether somebody else is using the output: it is not taken over.
    bool (*busy)(void *ctx);
    esp_err_t (*open)(void *ctx, int rate, int bits);
    esp_err_t (*write)(void *ctx, const int32_t *frames, size_t n);
    void (*flush)(void *ctx); // fades out, drops what is left and closes
    void (*drain)(void *ctx); // plays what is left and closes
    uint32_t (*underruns)(void *ctx); // of the output, ever
    int64_t (*now_us)(void *ctx);
    void *ctx;
} aka_snap_out_t;

// One write: the target of its first frame, the others follow at the rate.
typedef struct {
    uint64_t start; // frames written before it
    uint32_t n;
    bool silent; // put in by the writer, not of the stream
    int64_t target_us;
} aka_snap_segment_t;

typedef struct {
    aka_snap_out_t out;
    bool open;
    uint32_t rate;
    uint8_t bits;
    uint64_t written; // frames since the output was opened
    uint64_t played;  // of those, passed the tap
    int64_t next_us;  // the target that the next frame of the stream should have
    int64_t pushed_at_us;
    // The sync loop.
    float error_us; // smoothed; positive: late
    unsigned measures;
    unsigned far;   // measurements in a row that are hopelessly off
    int ppm;        // positive: the input is used up faster
    int64_t late_us; // still to be taken out in one step; negative: put in
    uint64_t ignore_before; // frames written before the last step
    bool restart;
    bool sounding; // the last block past the tap was of the stream
    // Counting.
    uint32_t underruns;
    uint32_t underrun_base;
    bool stalled; // closed for lack of data
    size_t head;
    size_t tail;
    aka_snap_segment_t segments[AKA_SNAP_SEGMENTS];
    int32_t scratch[AKA_SNAP_RESAMPLE_OUT_MAX * 2];
    aka_snap_resample_t resample;
} aka_snap_play_t;

void aka_snap_play_init(aka_snap_play_t *play, const aka_snap_out_t *out);
// At most AKA_SNAP_RESAMPLE_IN_MAX stereo frames; frames[0] is to be heard at
// `target_us`. Frames whose time has passed are dropped.
// ESP_ERR_INVALID_STATE: the output belongs to somebody else. Other errors are
// those of the output, which is closed then.
esp_err_t aka_snap_play_push(aka_snap_play_t *play, const int32_t *frames, size_t n, uint32_t rate,
                             uint8_t bits, int64_t target_us);
// From the tap: at `at_us` a block of `n` frames went to the output, `before`
// frames had gone before it since it was opened.
void aka_snap_play_measure(aka_snap_play_t *play, int64_t at_us, uint64_t before, size_t n);
// Now and then: closes the output once the stream has stopped coming.
void aka_snap_play_idle(aka_snap_play_t *play);
// Fades out and closes at once: mute, a lost server, the end of the mode.
void aka_snap_play_stop(aka_snap_play_t *play);
// Whether the stream itself is on the output, not the silence before it.
bool aka_snap_play_sounding(const aka_snap_play_t *play);
// Times the output ran dry, a stream that stalled and went on included.
uint32_t aka_snap_play_underruns(const aka_snap_play_t *play);
