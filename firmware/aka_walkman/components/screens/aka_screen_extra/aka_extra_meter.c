// The meter sums. Plain C, tested on the host.
#include <math.h>
#include <string.h>

#include "aka_extra_meter.h"

#define RING_MASK (AKA_EXTRA_RING_FRAMES - 1)
#define TWO_PI 6.28318530717958647692f
#define FULL_SCALE 32768.0f
// The power a full-scale sine leaves in the bins around it, through the Hann
// window: its peak bin is N/4, the neighbours half of that.
#define SINE_POWER (1.5f * (AKA_EXTRA_FFT_SIZE / 4) * (AKA_EXTRA_FFT_SIZE / 4))
// DoP: the top byte of a frame alternates between these two.
#define DOP_MARKER_A 0x05u
#define DOP_MARKER_B 0xFAu
#define RATE_WINDOW_MS 1000
#define RATE_TOLERANCE_PERCENT 4

// Band limits in Hz; band i is [EDGES[i], EDGES[i + 1]).
static const uint16_t EDGES[AKA_EXTRA_BANDS + 1] = {
    40, 80, 130, 200, 320, 500, 800, 1200, 2000, 3200, 5500, 10000, 18000,
};

static bool is_dop(const int32_t *frames, size_t n)
{
    if (n < 2) {
        return false;
    }
    const uint32_t first = (uint32_t)frames[0] >> 24;
    const uint32_t second = (uint32_t)frames[AKA_EXTRA_CHANNELS] >> 24;
    return (first == DOP_MARKER_A && second == DOP_MARKER_B)
           || (first == DOP_MARKER_B && second == DOP_MARKER_A);
}

void aka_extra_ring_push(aka_extra_ring_t *ring, const int32_t *frames, size_t n)
{
    const bool silent = is_dop(frames, n);
    const unsigned at = atomic_load_explicit(&ring->written, memory_order_relaxed);
    for (size_t i = 0; i < n; i++) {
        const size_t slot = (at + i) & RING_MASK;
        for (int c = 0; c < AKA_EXTRA_CHANNELS; c++) {
            ring->samples[c][slot] = silent ? 0
                                            : (int16_t)(frames[i * AKA_EXTRA_CHANNELS + c] >> 16);
        }
    }
    atomic_store_explicit(&ring->written, at + (unsigned)n, memory_order_release);
}

// The newest `AKA_EXTRA_FFT_SIZE` frames before `end`. The writer is far behind
// in the ring: it would have to add 1024 frames during this copy to reach them.
static void copy_latest(const aka_extra_ring_t *ring, unsigned end,
                        int16_t out[AKA_EXTRA_CHANNELS][AKA_EXTRA_FFT_SIZE])
{
    const unsigned start = end - AKA_EXTRA_FFT_SIZE;
    for (int c = 0; c < AKA_EXTRA_CHANNELS; c++) {
        for (unsigned i = 0; i < AKA_EXTRA_FFT_SIZE; i++) {
            out[c][i] = ring->samples[c][(start + i) & RING_MASK];
        }
    }
}

void aka_extra_fft_init(aka_extra_fft_t *fft)
{
    for (int i = 0; i < AKA_EXTRA_FFT_SIZE; i++) {
        fft->window[i] = 0.5f - 0.5f * cosf(TWO_PI * (float)i / AKA_EXTRA_FFT_SIZE);
    }
    for (int i = 0; i < AKA_EXTRA_FFT_SIZE / 2; i++) {
        fft->cosine[i] = cosf(TWO_PI * (float)i / AKA_EXTRA_FFT_SIZE);
        fft->sine[i] = sinf(TWO_PI * (float)i / AKA_EXTRA_FFT_SIZE);
    }
}

// Puts the samples into bit-reversed order, windowed, ready for the butterflies.
static void load(aka_extra_fft_t *fft, const int16_t *samples)
{
    unsigned reversed = 0;
    for (unsigned i = 0; i < AKA_EXTRA_FFT_SIZE; i++) {
        fft->re[reversed] = (float)samples[i] / FULL_SCALE * fft->window[i];
        fft->im[reversed] = 0.0f;
        unsigned bit = AKA_EXTRA_FFT_SIZE / 2;
        while (bit != 0 && (reversed & bit) != 0) {
            reversed ^= bit;
            bit >>= 1;
        }
        reversed |= bit;
    }
}

// Radix 2, decimation in time.
static void transform(aka_extra_fft_t *fft)
{
    for (int half = 1; half < AKA_EXTRA_FFT_SIZE; half *= 2) {
        const int stride = AKA_EXTRA_FFT_SIZE / (2 * half);
        for (int start = 0; start < AKA_EXTRA_FFT_SIZE; start += 2 * half) {
            for (int k = 0; k < half; k++) {
                const float wr = fft->cosine[k * stride];
                const float wi = -fft->sine[k * stride];
                const int a = start + k;
                const int b = a + half;
                const float re = fft->re[b] * wr - fft->im[b] * wi;
                const float im = fft->re[b] * wi + fft->im[b] * wr;
                fft->re[b] = fft->re[a] - re;
                fft->im[b] = fft->im[a] - im;
                fft->re[a] += re;
                fft->im[a] += im;
            }
        }
    }
}

// The first bin at or above `hz`.
static int bin_from(uint32_t hz, uint32_t rate)
{
    return (int)(((uint64_t)hz * AKA_EXTRA_FFT_SIZE + rate - 1) / rate);
}

static float to_db(float power, float reference)
{
    // Also catches a zero power, whose logarithm has no value.
    if (!(power > reference * 1e-12f)) {
        return AKA_EXTRA_SILENCE_DB;
    }
    return 10.0f * log10f(power / reference);
}

static float band_db(const aka_extra_fft_t *fft, int band, uint32_t rate)
{
    const int last_bin = AKA_EXTRA_FFT_SIZE / 2 - 1;
    int first = bin_from(EDGES[band], rate);
    int end = bin_from(EDGES[band + 1], rate);
    first = first < 1 ? 1 : first;
    first = first > last_bin ? last_bin : first;
    // A band narrower than a bin still shows the bin next to it.
    end = end <= first ? first + 1 : end;
    end = end > last_bin + 1 ? last_bin + 1 : end;

    float power = 0.0f;
    for (int i = first; i < end; i++) {
        power += fft->re[i] * fft->re[i] + fft->im[i] * fft->im[i];
    }
    return to_db(power, SINE_POWER);
}

void aka_extra_spectrum(aka_extra_fft_t *fft, const int16_t *samples, uint32_t rate,
                        float db[AKA_EXTRA_BANDS])
{
    load(fft, samples);
    transform(fft);
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        db[band] = band_db(fft, band, rate > 0 ? rate : AKA_EXTRA_DEFAULT_RATE);
    }
}

int aka_extra_band_of(uint32_t hz)
{
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        if (hz >= EDGES[band] && hz < EDGES[band + 1]) {
            return band;
        }
    }
    return -1;
}

float aka_extra_rms_db(const int16_t *samples, size_t n)
{
    float sum = 0.0f;
    for (size_t i = 0; i < n; i++) {
        const float x = (float)samples[i] / FULL_SCALE;
        sum += x * x;
    }
    // Half: the mean square of a full-scale sine.
    return n > 0 ? to_db(sum / (float)n, 0.5f) : AKA_EXTRA_SILENCE_DB;
}

int aka_extra_level_px(float db, int pixels)
{
    if (!(db > AKA_EXTRA_FLOOR_DB)) {
        return 0;
    }
    const float level = db < 0.0f ? db : 0.0f;
    return (int)lroundf((level - AKA_EXTRA_FLOOR_DB) / -AKA_EXTRA_FLOOR_DB * (float)pixels);
}

int aka_extra_peak_px(aka_extra_peak_t peak, uint32_t now_ms)
{
    const uint32_t fallen = (now_ms - peak.since_ms) / AKA_EXTRA_PEAK_FALL_MS;
    return fallen < (uint32_t)peak.px ? peak.px - (int)fallen : 0;
}

aka_extra_peak_t aka_extra_peak_update(aka_extra_peak_t peak, int level_px, uint32_t now_ms)
{
    if (level_px >= aka_extra_peak_px(peak, now_ms)) {
        return (aka_extra_peak_t){.px = level_px, .since_ms = now_ms};
    }
    return peak;
}

uint32_t aka_extra_rate_of(uint32_t frames, uint32_t ms)
{
    static const uint32_t RATES[] = {44100, 48000, 88200, 96000, 176400, 192000, 352800};
    if (ms == 0) {
        return 0;
    }
    const uint64_t measured = (uint64_t)frames * 1000 / ms;
    uint32_t best = 0;
    uint64_t best_off = UINT64_MAX;
    for (size_t i = 0; i < sizeof(RATES) / sizeof(RATES[0]); i++) {
        const uint64_t off = measured > RATES[i] ? measured - RATES[i] : RATES[i] - measured;
        if (off < best_off && off * 100 <= (uint64_t)RATES[i] * RATE_TOLERANCE_PERCENT) {
            best = RATES[i];
            best_off = off;
        }
    }
    return best;
}

// The audio interface does not tell the output rate, so it is counted. A window
// with a pause or a gap in it matches no rate and changes nothing.
static void measure_rate(aka_extra_analyzer_t *analyzer, unsigned written, uint32_t now_ms)
{
    const uint32_t ms = now_ms - analyzer->mark_ms;
    if (ms < RATE_WINDOW_MS) {
        return;
    }
    const uint32_t rate = aka_extra_rate_of(written - analyzer->mark_frames, ms);
    if (rate != 0) {
        analyzer->rate = rate;
    }
    analyzer->mark_ms = now_ms;
    analyzer->mark_frames = written;
}

static void spectrum_levels(aka_extra_analyzer_t *analyzer, aka_extra_fft_t *fft,
                            aka_extra_levels_t *levels)
{
    // The two channels average into one: a tone on one of them only shows 6 dB
    // lower.
    for (int i = 0; i < AKA_EXTRA_FFT_SIZE; i++) {
        analyzer->mono[i] = (int16_t)((analyzer->latest[0][i] + analyzer->latest[1][i]) / 2);
    }
    float db[AKA_EXTRA_BANDS];
    aka_extra_spectrum(fft, analyzer->mono, analyzer->rate, db);
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        levels->bars[band] = aka_extra_level_px(db[band], AKA_EXTRA_SPECTRUM_PIXELS);
    }
    for (int c = 0; c < AKA_EXTRA_CHANNELS; c++) {
        levels->vu[c] = aka_extra_level_px(
            aka_extra_rms_db(analyzer->latest[c], AKA_EXTRA_FFT_SIZE), AKA_EXTRA_VU_PIXELS);
    }
}

static void hold_peaks(aka_extra_analyzer_t *analyzer, aka_extra_levels_t *levels, uint32_t now_ms)
{
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        analyzer->peaks[band] = aka_extra_peak_update(analyzer->peaks[band], levels->bars[band],
                                                      now_ms);
        levels->peaks[band] = aka_extra_peak_px(analyzer->peaks[band], now_ms);
    }
    for (int c = 0; c < AKA_EXTRA_CHANNELS; c++) {
        analyzer->vu_peaks[c] = aka_extra_peak_update(analyzer->vu_peaks[c], levels->vu[c], now_ms);
        levels->vu_peaks[c] = aka_extra_peak_px(analyzer->vu_peaks[c], now_ms);
    }
}

aka_extra_levels_t aka_extra_analyze(aka_extra_analyzer_t *analyzer, aka_extra_fft_t *fft,
                                     const aka_extra_ring_t *ring, uint32_t now_ms)
{
    aka_extra_levels_t levels = {0};
    const unsigned written = atomic_load_explicit(&ring->written, memory_order_acquire);
    measure_rate(analyzer, written, now_ms);
    if (written != analyzer->seen) {
        analyzer->seen = written;
        copy_latest(ring, written, analyzer->latest);
        spectrum_levels(analyzer, fft, &levels);
    }
    hold_peaks(analyzer, &levels, now_ms);
    return levels;
}
