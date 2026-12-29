// See aka_ap_resample.h.
#include "aka_ap_resample.h"

#include "esp_heap_caps.h"
#include "resampler.h"

#define CHANNELS 2
#define TAPS 48
#define FILTERS 160 // 48000 / gcd(44100, 48000): every phase has its own
#define IN_RATE 44100.0
#define OUT_RATE 48000.0
#define S16_SCALE 32768.0f
#define S32_SCALE 2147483648.0f

struct aka_ap_resample {
    Resample *filter;
    float in[AKA_AP_RESAMPLE_IN_MAX * CHANNELS];
    float out[AKA_AP_RESAMPLE_OUT_MAX * CHANNELS];
};

esp_err_t aka_ap_resample_create(aka_ap_resample_t **out)
{
    *out = NULL;
    aka_ap_resample_t *resample = heap_caps_calloc_prefer(1, sizeof(*resample), 2,
                                                          MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
    if (resample == NULL) {
        return ESP_ERR_NO_MEM;
    }
    resample->filter = resampleFixedRatioInit(CHANNELS, TAPS, FILTERS, IN_RATE, OUT_RATE, 0,
                                              SUBSAMPLE_INTERPOLATE | INCLUDE_LOWPASS
                                                  | BLACKMAN_HARRIS);
    if (resample->filter == NULL) {
        heap_caps_free(resample);
        return ESP_ERR_NO_MEM;
    }
    *out = resample;
    return ESP_OK;
}

static int32_t to_s32(float sample)
{
    if (sample >= 1.0f) {
        return INT32_MAX;
    }
    return sample > -1.0f ? (int32_t)(sample * S32_SCALE) : INT32_MIN;
}

size_t aka_ap_resample_run(aka_ap_resample_t *resample, const int16_t *in, size_t n, int32_t *out)
{
    const size_t taken = n < AKA_AP_RESAMPLE_IN_MAX ? n : AKA_AP_RESAMPLE_IN_MAX;
    for (size_t i = 0; i < taken * CHANNELS; i++) {
        resample->in[i] = (float)in[i] / S16_SCALE;
    }
    const ResampleResult done =
        resampleProcessInterleaved(resample->filter, resample->in, (int)taken, resample->out,
                                   AKA_AP_RESAMPLE_OUT_MAX, OUT_RATE / IN_RATE);
    for (size_t i = 0; i < done.output_generated * CHANNELS; i++) {
        out[i] = to_s32(resample->out[i]);
    }
    return done.output_generated;
}

void aka_ap_resample_reset(aka_ap_resample_t *resample)
{
    resampleReset(resample->filter);
}

void aka_ap_resample_destroy(aka_ap_resample_t *resample)
{
    if (resample == NULL) {
        return;
    }
    resampleFree(resample->filter);
    heap_caps_free(resample);
}
