#include <math.h>
#include <string.h>

#include "aka_snap_resample.h"

#define TAPS AKA_SNAP_RESAMPLE_TAPS
#define PHASES AKA_SNAP_RESAMPLE_PHASES
#define HALF (TAPS / 2)
#define LEAD (HALF - 1) // input frames that an output frame needs before it
#define PI 3.14159265358979323846
// The largest float below 2^31.
#define SAMPLE_MAX 2147483520.0f

static double sinc(double x)
{
    return x == 0.0 ? 1.0 : sin(PI * x) / (PI * x);
}

// Blackman, over -HALF..HALF.
static double window(double x)
{
    const double t = PI * x / HALF;
    return 0.42 + 0.5 * cos(t) + 0.08 * cos(2.0 * t);
}

void aka_snap_resample_init(aka_snap_resample_t *resample)
{
    for (int phase = 0; phase <= PHASES; phase++) {
        float *row = &resample->table[phase * TAPS];
        const double frac = (double)phase / PHASES;
        double sum = 0.0;
        for (int k = 0; k < TAPS; k++) {
            const double x = k - LEAD - frac;
            row[k] = (float)(sinc(x) * window(x));
            sum += row[k];
        }
        for (int k = 0; k < TAPS; k++) {
            row[k] = (float)(row[k] / sum);
        }
    }
    aka_snap_resample_reset(resample);
}

void aka_snap_resample_reset(aka_snap_resample_t *resample)
{
    memset(resample->work, 0, LEAD * 2 * sizeof(*resample->work));
    resample->held = LEAD;
    resample->pos = LEAD;
}

double aka_snap_resample_pending(const aka_snap_resample_t *resample)
{
    return (double)resample->held - resample->pos;
}

static int32_t to_sample(float value)
{
    value = value > SAMPLE_MAX ? SAMPLE_MAX : value < -SAMPLE_MAX ? -SAMPLE_MAX : value;
    return (int32_t)value;
}

static void interpolate(const aka_snap_resample_t *resample, const int32_t *x, float frac,
                        int32_t *out)
{
    const float scaled = frac * PHASES;
    const int phase = (int)scaled < PHASES ? (int)scaled : PHASES - 1;
    const float between = scaled - (float)phase;
    const float *a = &resample->table[phase * TAPS];
    const float *b = a + TAPS;
    float left = 0.0f;
    float right = 0.0f;
    for (int k = 0; k < TAPS; k++) {
        const float tap = a[k] + between * (b[k] - a[k]);
        left += tap * (float)x[2 * k];
        right += tap * (float)x[2 * k + 1];
    }
    out[0] = to_sample(left);
    out[1] = to_sample(right);
}

size_t aka_snap_resample_run(aka_snap_resample_t *resample, const int32_t *in, size_t n,
                             double step, int32_t *out)
{
    if (n > AKA_SNAP_RESAMPLE_IN_MAX) {
        n = AKA_SNAP_RESAMPLE_IN_MAX;
    }
    int32_t *work = resample->work;
    memcpy(&work[resample->held * 2], in, n * 2 * sizeof(*in));
    resample->held += n;
    double pos = resample->pos;
    size_t made = 0;
    while (made < AKA_SNAP_RESAMPLE_OUT_MAX && (size_t)pos + HALF < resample->held) {
        const size_t whole = (size_t)pos;
        const float frac = (float)(pos - (double)whole);
        if (frac == 0.0f) {
            memcpy(&out[made * 2], &work[whole * 2], 2 * sizeof(*out));
        } else {
            interpolate(resample, &work[(whole - LEAD) * 2], frac, &out[made * 2]);
        }
        made++;
        pos += step;
    }
    const size_t drop = (size_t)pos - LEAD;
    memmove(work, &work[drop * 2], (resample->held - drop) * 2 * sizeof(*work));
    resample->held -= drop;
    resample->pos = pos - (double)drop;
    return made;
}
