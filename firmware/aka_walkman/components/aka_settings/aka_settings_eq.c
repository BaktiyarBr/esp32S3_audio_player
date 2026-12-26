// The custom equaliser bands as text, "hz*10,gain*10,q*100;" for each of the
// ten. Plain C, tested on the host.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "aka_dsp.h"
#include "aka_settings_eq.h"

#define HZ_SCALE 10.0f
#define GAIN_SCALE 10.0f
#define Q_SCALE 100.0f

bool aka_settings_eq_print(char *out, size_t size)
{
    size_t used = 0;
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        aka_dsp_band_t band;
        if (aka_dsp_eq_band(i, &band) != ESP_OK) {
            return false;
        }
        const int length = snprintf(out + used, size - used, "%ld,%ld,%ld;",
                                    lroundf(band.hz * HZ_SCALE),
                                    lroundf(band.gain_db * GAIN_SCALE),
                                    lroundf(band.q * Q_SCALE));
        if (length < 0 || (size_t)length >= size - used) {
            return false;
        }
        used += (size_t)length;
    }
    return true;
}

static bool within(float value, float min, float max)
{
    return value >= min && value <= max;
}

// Ten bands, each of them one that aka_dsp takes.
static bool parse(const char *text, aka_dsp_band_t bands[AKA_DSP_BANDS])
{
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        long hz = 0;
        long gain = 0;
        long q = 0;
        int length = 0;
        if (sscanf(text, "%ld,%ld,%ld;%n", &hz, &gain, &q, &length) != 3 || length == 0) {
            return false;
        }
        bands[i] = (aka_dsp_band_t){.hz = (float)hz / HZ_SCALE,
                                    .gain_db = (float)gain / GAIN_SCALE,
                                    .q = (float)q / Q_SCALE};
        if (!within(bands[i].hz, AKA_DSP_HZ_MIN, AKA_DSP_HZ_MAX)
            || !within(bands[i].gain_db, -AKA_DSP_GAIN_MAX_DB, AKA_DSP_GAIN_MAX_DB)
            || !within(bands[i].q, AKA_DSP_Q_MIN, AKA_DSP_Q_MAX)) {
            return false;
        }
        text += length;
    }
    return *text == '\0';
}

bool aka_settings_eq_valid(const char *text)
{
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    return parse(text, bands);
}

esp_err_t aka_settings_eq_apply(const char *text)
{
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    if (!parse(text, bands)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_OK;
    for (size_t i = 0; err == ESP_OK && i < AKA_DSP_BANDS; i++) {
        err = aka_dsp_set_eq_band(i, &bands[i]);
    }
    return err;
}
