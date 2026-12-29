// The sums behind the spectrum and VU screens: a ring of the last samples, the
// FFT, the 12 bands, levels in pixels and the falling peaks. Plain C, tested on
// the host.
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_EXTRA_BANDS 12
#define AKA_EXTRA_CHANNELS 2
#define AKA_EXTRA_FFT_SIZE 1024
#define AKA_EXTRA_RING_FRAMES 2048 // a power of two, above the FFT size
#define AKA_EXTRA_DEFAULT_RATE 44100
#define AKA_EXTRA_FLOOR_DB (-48.0f) // an empty bar; 0 dBFS is a full one
#define AKA_EXTRA_SILENCE_DB (-120.0f)
#define AKA_EXTRA_PEAK_FALL_MS 60 // per pixel

#define AKA_EXTRA_SPECTRUM_PIXELS 46 // height of a full spectrum bar
#define AKA_EXTRA_VU_PIXELS 80       // steps of a full VU level

// The last frames that were played. The audio tap writes, one other task reads.
typedef struct {
    int16_t samples[AKA_EXTRA_CHANNELS][AKA_EXTRA_RING_FRAMES];
    atomic_uint written; // frames since the start, wrapping
} aka_extra_ring_t;

// Appends stereo frames (two left-aligned int32_t each). DSD sent as DoP holds
// no levels to show and is stored as silence. Never blocks.
void aka_extra_ring_push(aka_extra_ring_t *ring, const int32_t *frames, size_t n);

// Tables and scratch memory of the FFT.
typedef struct {
    float window[AKA_EXTRA_FFT_SIZE];
    float cosine[AKA_EXTRA_FFT_SIZE / 2];
    float sine[AKA_EXTRA_FFT_SIZE / 2];
    float re[AKA_EXTRA_FFT_SIZE];
    float im[AKA_EXTRA_FFT_SIZE];
} aka_extra_fft_t;

void aka_extra_fft_init(aka_extra_fft_t *fft);

// The level of each band in dBFS (a full-scale sine is 0) for
// AKA_EXTRA_FFT_SIZE samples at `rate`.
void aka_extra_spectrum(aka_extra_fft_t *fft, const int16_t *samples, uint32_t rate,
                        float db[AKA_EXTRA_BANDS]);
// The band a frequency belongs to, or -1 outside all of them.
int aka_extra_band_of(uint32_t hz);
// RMS level in dBFS; a full-scale sine is 0.
float aka_extra_rms_db(const int16_t *samples, size_t n);
// A level as a bar of 0..`pixels`.
int aka_extra_level_px(float db, int pixels);

// A peak marker: where it was last set, and when.
typedef struct {
    int px;
    uint32_t since_ms;
} aka_extra_peak_t;

// Where the peak is now: one pixel lower every AKA_EXTRA_PEAK_FALL_MS.
int aka_extra_peak_px(aka_extra_peak_t peak, uint32_t now_ms);
// The peak after a new level: a level at or above it lifts it.
aka_extra_peak_t aka_extra_peak_update(aka_extra_peak_t peak, int level_px, uint32_t now_ms);

// The standard output rate that `frames` in `ms` comes to, or 0 if none is near.
uint32_t aka_extra_rate_of(uint32_t frames, uint32_t ms);

// What one picture of the meters shows, in pixels.
typedef struct {
    int bars[AKA_EXTRA_BANDS];
    int peaks[AKA_EXTRA_BANDS];
    int vu[AKA_EXTRA_CHANNELS];
    int vu_peaks[AKA_EXTRA_CHANNELS];
} aka_extra_levels_t;

// Carried from one picture to the next. Start from a zeroed one.
typedef struct {
    aka_extra_peak_t peaks[AKA_EXTRA_BANDS];
    aka_extra_peak_t vu_peaks[AKA_EXTRA_CHANNELS];
    uint32_t seen;    // frames written at the previous picture
    uint32_t rate;    // 0: not measured yet
    uint32_t mark_ms; // start of the rate measurement
    uint32_t mark_frames;
    int16_t latest[AKA_EXTRA_CHANNELS][AKA_EXTRA_FFT_SIZE];
    int16_t mono[AKA_EXTRA_FFT_SIZE];
} aka_extra_analyzer_t;

// The next picture. Without new samples since the last one the bars are empty.
aka_extra_levels_t aka_extra_analyze(aka_extra_analyzer_t *analyzer, aka_extra_fft_t *fft,
                                     const aka_extra_ring_t *ring, uint32_t now_ms);
