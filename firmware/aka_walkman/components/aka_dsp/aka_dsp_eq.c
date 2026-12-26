// Plain C, tested on the host. aka_dsp_eq_process runs in the audio feed task:
// no allocation, no lock, no log.
#include <math.h>
#include <string.h>

#include "aka_dsp_eq.h"

#define PI_F 3.14159265f
#define RAMP_CHUNK 16         // frames between two coefficient updates
#define STATE_SILENT 1.0e-6f  // in 32-bit sample units; keeps denormals out

static const float CENTRE_HZ[AKA_DSP_BANDS] = {32.0f,   64.0f,   125.0f,  250.0f,  500.0f,
                                               1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f};

static const float PRESET_GAIN_DB[AKA_DSP_PRESET_CUSTOM][AKA_DSP_BANDS] = {
    [AKA_DSP_PRESET_FLAT] = {0.0f},
    [AKA_DSP_PRESET_WARM] = {2.0f, 3.0f, 3.0f, 2.0f, 1.0f, 0.5f, -0.5f, -1.5f, -2.0f, -3.0f},
    [AKA_DSP_PRESET_BASS] = {6.0f, 5.0f, 4.0f, 2.0f},
    [AKA_DSP_PRESET_VOCAL] = {-2.0f, -2.0f, -1.0f, 0.0f, 1.0f, 3.0f, 3.0f, 2.0f, 0.0f, -1.0f},
};

bool aka_dsp_eq_rate_supported(uint32_t rate)
{
    return rate == 44100 || rate == 48000 || rate == 88200 || rate == 96000 || rate == 176400
           || rate == 192000;
}

void aka_dsp_eq_preset_bands(aka_dsp_preset_t preset, aka_dsp_band_t bands[AKA_DSP_BANDS])
{
    const unsigned row = (unsigned)preset < AKA_DSP_PRESET_CUSTOM ? (unsigned)preset : 0;
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        bands[i] = (aka_dsp_band_t){
            .hz = CENTRE_HZ[i], .gain_db = PRESET_GAIN_DB[row][i], .q = AKA_DSP_Q_DEFAULT};
    }
}

bool aka_dsp_eq_flat(const aka_dsp_band_t bands[AKA_DSP_BANDS])
{
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        if (bands[i].gain_db != 0.0f) {
            return false;
        }
    }
    return true;
}

aka_dsp_coef_t aka_dsp_eq_design(const aka_dsp_band_t *band, uint32_t rate)
{
    const float amplitude = powf(10.0f, band->gain_db / 40.0f);
    const float k = 1.0f / (band->q * amplitude);
    return (aka_dsp_coef_t){
        .g = tanf(PI_F * band->hz / (float)rate),
        .k = k,
        .mix = k * (amplitude * amplitude - 1.0f),
    };
}

static void derive(aka_dsp_section_t *section)
{
    const float g = section->now.g;
    section->a1 = 1.0f / (1.0f + g * (g + section->now.k));
    section->a2 = g * section->a1;
    section->a3 = g * section->a2;
}

void aka_dsp_eq_init(aka_dsp_eq_t *eq)
{
    memset(eq, 0, sizeof(*eq));
    eq->dither = AKA_DSP_DITHER_SEED;
}

static void clear_state(aka_dsp_eq_t *eq)
{
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        memset(eq->section[i].state, 0, sizeof(eq->section[i].state));
    }
}

// The ramp is over, or there is none.
static void arrive(aka_dsp_eq_t *eq)
{
    eq->ramp_left = 0;
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        eq->section[i].now = eq->section[i].target;
        derive(&eq->section[i]);
    }
    if (eq->stopping) {
        eq->stopping = false;
        eq->running = false;
    }
}

static void begin_ramp(aka_dsp_eq_t *eq, uint32_t frames)
{
    if (frames == 0) {
        arrive(eq);
        return;
    }
    const float per_frame = 1.0f / (float)frames;
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        aka_dsp_section_t *s = &eq->section[i];
        s->step = (aka_dsp_coef_t){
            .g = (s->target.g - s->now.g) * per_frame,
            .k = (s->target.k - s->now.k) * per_frame,
            .mix = (s->target.mix - s->now.mix) * per_frame,
        };
        derive(s);
    }
    eq->ramp_left = frames;
}

void aka_dsp_eq_set(aka_dsp_eq_t *eq, const aka_dsp_coef_t coefs[AKA_DSP_BANDS],
                    uint32_t ramp_frames)
{
    if (coefs == NULL) {
        if (!eq->running) {
            return;
        }
        for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
            eq->section[i].target = eq->section[i].now;
            eq->section[i].target.mix = 0.0f;
        }
        eq->stopping = true;
        begin_ramp(eq, ramp_frames);
        return;
    }
    const bool fresh = !eq->running || ramp_frames == 0;
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        eq->section[i].target = coefs[i];
        if (!eq->running) { // fades in from flat
            eq->section[i].now = coefs[i];
            eq->section[i].now.mix = 0.0f;
        }
    }
    if (fresh) {
        clear_state(eq);
    }
    eq->running = true;
    eq->stopping = false;
    begin_ramp(eq, ramp_frames);
}

// One section over both channels, with everything in registers.
static void run_section(aka_dsp_section_t *section, float *frames, size_t n)
{
    const float a1 = section->a1;
    const float a2 = section->a2;
    const float a3 = section->a3;
    const float mix = section->now.mix;
    float l1 = section->state[0][0];
    float l2 = section->state[0][1];
    float r1 = section->state[1][0];
    float r2 = section->state[1][1];
    for (size_t i = 0; i < n; i++) {
        const float left = frames[2 * i];
        const float right = frames[2 * i + 1];
        const float l3 = left - l2;
        const float r3 = right - r2;
        const float lband = a1 * l1 + a2 * l3;
        const float rband = a1 * r1 + a2 * r3;
        const float llow = l2 + a2 * l1 + a3 * l3;
        const float rlow = r2 + a2 * r1 + a3 * r3;
        l1 = 2.0f * lband - l1;
        r1 = 2.0f * rband - r1;
        l2 = 2.0f * llow - l2;
        r2 = 2.0f * rlow - r2;
        frames[2 * i] = left + mix * lband;
        frames[2 * i + 1] = right + mix * rband;
    }
    section->state[0][0] = l1;
    section->state[0][1] = l2;
    section->state[1][0] = r1;
    section->state[1][1] = r2;
}

// Moves the coefficients `n` frames along the ramp.
static void advance(aka_dsp_eq_t *eq, size_t n)
{
    if (n >= eq->ramp_left) {
        arrive(eq);
        return;
    }
    eq->ramp_left -= (uint32_t)n;
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        aka_dsp_section_t *s = &eq->section[i];
        s->now.g += s->step.g * (float)n;
        s->now.k += s->step.k * (float)n;
        s->now.mix += s->step.mix * (float)n;
        derive(s);
    }
}

static void filter(aka_dsp_eq_t *eq, size_t frames)
{
    size_t done = 0;
    while (done < frames) {
        size_t n = frames - done;
        if (eq->ramp_left > 0) {
            n = n < RAMP_CHUNK ? n : RAMP_CHUNK;
            advance(eq, n);
        }
        for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
            run_section(&eq->section[i], &eq->work[2 * done], n);
        }
        done += n;
    }
}

static void drop_silence(aka_dsp_eq_t *eq)
{
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        float *state = &eq->section[i].state[0][0];
        for (size_t j = 0; j < 4; j++) {
            state[j] = fabsf(state[j]) < STATE_SILENT ? 0.0f : state[j];
        }
    }
}

void aka_dsp_eq_process(aka_dsp_eq_t *eq, int32_t *frames, size_t n, int bits)
{
    const aka_dsp_quant_t quant = aka_dsp_quant(bits);
    for (size_t at = 0; at < n && eq->running;) {
        const size_t block = n - at < AKA_DSP_EQ_BLOCK ? n - at : AKA_DSP_EQ_BLOCK;
        int32_t *samples = &frames[2 * at];
        for (size_t i = 0; i < 2 * block; i++) {
            eq->work[i] = (float)samples[i];
        }
        filter(eq, block);
        for (size_t i = 0; i < 2 * block; i++) {
            samples[i] = aka_dsp_sample(eq->work[i], &quant, &eq->dither);
        }
        drop_silence(eq);
        at += block;
    }
}
