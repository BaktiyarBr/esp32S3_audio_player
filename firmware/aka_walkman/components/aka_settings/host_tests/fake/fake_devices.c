// aka_dsp, the DAC's gain, gapless and the display's settings. The screen test
// links the real display driver, whose two calls then stand in for these.
#include <string.h>

#include "aka_cs43131.h"
#include "aka_dsp.h"
#include "aka_lcd.h"
#include "aka_player.h"
#include "fake_settings.h"

fake_devices_t fake_devices;

void fake_devices_reset(void)
{
    memset(&fake_devices, 0, sizeof(fake_devices));
    fake_devices.volume = AKA_DSP_VOLUME_DEFAULT;
    fake_devices.eq_on = true;
    fake_devices.gain = -1;
    fake_devices.gapless = true;
    for (int i = 0; i < AKA_DSP_BANDS; i++) {
        fake_devices.bands[i] = (aka_dsp_band_t){.hz = 100.0f * (float)(i + 1),
                                                 .q = AKA_DSP_Q_DEFAULT};
    }
}

esp_err_t aka_dsp_set_volume(int volume)
{
    if (volume < 0 || volume > AKA_DSP_VOLUME_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (fake_devices.volume_error == ESP_OK) {
        fake_devices.volume = volume;
    }
    return fake_devices.volume_error;
}

int aka_dsp_volume(void)
{
    return fake_devices.volume;
}

esp_err_t aka_dsp_set_rg_mode(aka_dsp_rg_mode_t mode)
{
    fake_devices.rg = (int)mode;
    return ESP_OK;
}

aka_dsp_rg_mode_t aka_dsp_rg_mode(void)
{
    return (aka_dsp_rg_mode_t)fake_devices.rg;
}
void aka_dsp_set_eq_enabled(bool on)
{
    fake_devices.eq_on = on;
}
bool aka_dsp_eq_enabled(void)
{
    return fake_devices.eq_on;
}

esp_err_t aka_dsp_set_eq_preset(aka_dsp_preset_t preset)
{
    fake_devices.preset = (int)preset;
    return ESP_OK;
}

aka_dsp_preset_t aka_dsp_eq_preset(void)
{
    return (aka_dsp_preset_t)fake_devices.preset;
}

esp_err_t aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band)
{
    if (index >= AKA_DSP_BANDS || band->hz < AKA_DSP_HZ_MIN || band->hz > AKA_DSP_HZ_MAX
        || band->q < AKA_DSP_Q_MIN || band->q > AKA_DSP_Q_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    fake_devices.bands[index] = *band;
    fake_devices.preset = AKA_DSP_PRESET_CUSTOM;
    return ESP_OK;
}

esp_err_t aka_dsp_eq_band(size_t index, aka_dsp_band_t *out)
{
    *out = fake_devices.bands[index];
    return ESP_OK;
}

esp_err_t aka_cs43131_set_gain(aka_cs43131_gain_t profile)
{
    fake_devices.gain = (int)profile;
    return ESP_OK;
}

esp_err_t aka_player_set_gapless(bool on)
{
    fake_devices.gapless = on;
    return ESP_OK;
}

__attribute__((weak)) esp_err_t aka_lcd_set_backlight(int percent)
{
    fake_devices.backlight = percent;
    return ESP_OK;
}

__attribute__((weak)) esp_err_t aka_lcd_set_contrast(int contrast)
{
    fake_devices.contrast = contrast;
    return ESP_OK;
}
