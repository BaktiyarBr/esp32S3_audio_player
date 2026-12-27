// The settings and what follows from them. Plain C, tested on the host.
#include <inttypes.h>
#include <math.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_cs43131.h"
#include "aka_dsp_port.h"
#include "aka_dsp_priv.h"
#include "aka_player.h"
#include "esp_log.h"

// Behind aka_dsp_port_lock.
typedef struct {
    int volume;
    aka_dsp_rg_mode_t rg_mode;
    float rg_preamp_db;
    bool eq_off;
    aka_dsp_preset_t preset;
    bool custom_set;
    aka_dsp_band_t custom[AKA_DSP_BANDS];
} settings_t;

static const settings_t DEFAULTS = {.volume = AKA_DSP_VOLUME_DEFAULT};
static settings_t settings = {.volume = AKA_DSP_VOLUME_DEFAULT};

static aka_dsp_shared_t shared; // behind aka_dsp_port_shared_lock

void aka_dsp_shared_read(aka_dsp_shared_t *out)
{
    aka_dsp_port_shared_lock();
    *out = shared;
    aka_dsp_port_shared_unlock();
}

// Lock held.
static void bands_in_use(aka_dsp_band_t bands[AKA_DSP_BANDS])
{
    if (settings.preset == AKA_DSP_PRESET_CUSTOM && settings.custom_set) {
        memcpy(bands, settings.custom, sizeof(settings.custom));
        return;
    }
    aka_dsp_eq_preset_bands(settings.preset, bands);
}

// Works out the filters for `next` and hands it to the hooks. Lock held.
static void publish(aka_dsp_shared_t *next)
{
    const aka_dsp_shared_t before = *next;
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    bands_in_use(bands);
    const bool wanted = !settings.eq_off && !aka_dsp_eq_flat(bands);
    const bool supported = aka_dsp_eq_rate_supported(next->rate);
    next->eq_active = wanted && supported;
    for (size_t i = 0; next->eq_active && i < AKA_DSP_BANDS; i++) {
        next->coefs[i] = aka_dsp_eq_design(&bands[i], next->rate);
    }
    const bool same_eq = next->eq_active == before.eq_active
                         && memcmp(next->coefs, before.coefs, sizeof(next->coefs)) == 0;
    next->eq_changes += same_eq ? 0 : 1; // not for a change of ReplayGain
    next->rg_mode = settings.rg_mode;
    next->rg_preamp_db = settings.rg_preamp_db;

    aka_dsp_port_shared_lock();
    shared = *next;
    aka_dsp_port_shared_unlock();

    if (wanted && !supported && next->rate != 0) {
        ESP_LOGW(AKA_DSP_TAG, "eq bypass rate=%" PRIu32, next->rate);
    }
}

// Lock held.
static void apply_settings(void)
{
    aka_dsp_shared_t next;
    aka_dsp_shared_read(&next);
    publish(&next);
}

void aka_dsp_stream_opened(int rate, int bits, uint32_t flags)
{
    aka_dsp_port_lock();
    aka_dsp_shared_t next;
    aka_dsp_shared_read(&next);
    const bool new_rate = next.rate != (uint32_t)rate;
    next.rate = (uint32_t)rate;
    next.bits = bits;
    next.flags = flags;
    next.streams++;
    if (new_rate) {
        next.eq_restarts++;
        publish(&next);
    } else { // the filters stay as they are
        aka_dsp_port_shared_lock();
        shared = next;
        aka_dsp_port_shared_unlock();
    }
    aka_dsp_port_unlock();
}

// ---------------- volume ----------------

esp_err_t aka_dsp_set_volume(int volume)
{
    if (volume < 0 || volume > AKA_DSP_VOLUME_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_dsp_port_lock();
    const esp_err_t err = aka_cs43131_set_volume_db(aka_dsp_volume_db(volume));
    if (err == ESP_OK) {
        settings.volume = volume;
    } else {
        ESP_LOGW(AKA_DSP_TAG, "volume not set rc=%s", esp_err_to_name(err));
    }
    aka_dsp_port_unlock();
    return err;
}

void aka_dsp_dac_ready(void)
{
    aka_dsp_port_lock();
    const esp_err_t err = aka_cs43131_set_volume_db(aka_dsp_volume_db(settings.volume));
    aka_dsp_port_unlock();
    if (err != ESP_OK) {
        ESP_LOGW(AKA_DSP_TAG, "volume not set rc=%s", esp_err_to_name(err));
    }
}

int aka_dsp_volume(void)
{
    aka_dsp_port_lock();
    const int volume = settings.volume;
    aka_dsp_port_unlock();
    return volume;
}

// ---------------- ReplayGain ----------------

esp_err_t aka_dsp_set_rg_mode(aka_dsp_rg_mode_t mode)
{
    if ((unsigned)mode >= AKA_DSP_RG_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_dsp_port_lock();
    settings.rg_mode = mode;
    apply_settings();
    aka_dsp_port_unlock();
    return ESP_OK;
}

aka_dsp_rg_mode_t aka_dsp_rg_mode(void)
{
    aka_dsp_port_lock();
    const aka_dsp_rg_mode_t mode = settings.rg_mode;
    aka_dsp_port_unlock();
    return mode;
}

esp_err_t aka_dsp_set_rg_preamp(float db)
{
    if (!isfinite(db) || fabsf(db) > AKA_DSP_PREAMP_MAX_DB) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_dsp_port_lock();
    settings.rg_preamp_db = db;
    apply_settings();
    aka_dsp_port_unlock();
    return ESP_OK;
}

float aka_dsp_rg_preamp(void)
{
    aka_dsp_port_lock();
    const float db = settings.rg_preamp_db;
    aka_dsp_port_unlock();
    return db;
}

// ---------------- equaliser ----------------

void aka_dsp_set_eq_enabled(bool on)
{
    aka_dsp_port_lock();
    settings.eq_off = !on;
    apply_settings();
    aka_dsp_port_unlock();
}

bool aka_dsp_eq_enabled(void)
{
    aka_dsp_port_lock();
    const bool on = !settings.eq_off;
    aka_dsp_port_unlock();
    return on;
}

esp_err_t aka_dsp_set_eq_preset(aka_dsp_preset_t preset)
{
    if ((unsigned)preset >= AKA_DSP_PRESET_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_dsp_port_lock();
    settings.preset = preset;
    apply_settings();
    aka_dsp_port_unlock();
    return ESP_OK;
}

aka_dsp_preset_t aka_dsp_eq_preset(void)
{
    aka_dsp_port_lock();
    const aka_dsp_preset_t preset = settings.preset;
    aka_dsp_port_unlock();
    return preset;
}

static bool within(float value, float min, float max)
{
    return isfinite(value) && value >= min && value <= max;
}

esp_err_t aka_dsp_set_eq_band(size_t index, const aka_dsp_band_t *band)
{
    if (index >= AKA_DSP_BANDS || band == NULL
        || !within(band->hz, AKA_DSP_HZ_MIN, AKA_DSP_HZ_MAX)
        || !within(band->gain_db, -AKA_DSP_GAIN_MAX_DB, AKA_DSP_GAIN_MAX_DB)
        || !within(band->q, AKA_DSP_Q_MIN, AKA_DSP_Q_MAX)) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_dsp_port_lock();
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    bands_in_use(bands);
    bands[index] = *band;
    memcpy(settings.custom, bands, sizeof(settings.custom));
    settings.custom_set = true;
    settings.preset = AKA_DSP_PRESET_CUSTOM;
    apply_settings();
    aka_dsp_port_unlock();
    return ESP_OK;
}

esp_err_t aka_dsp_eq_band(size_t index, aka_dsp_band_t *out)
{
    if (index >= AKA_DSP_BANDS || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_dsp_port_lock();
    aka_dsp_band_t bands[AKA_DSP_BANDS];
    bands_in_use(bands);
    *out = bands[index];
    aka_dsp_port_unlock();
    return ESP_OK;
}

const char *aka_dsp_preset_name(aka_dsp_preset_t preset)
{
    static const char *const NAMES[AKA_DSP_PRESET_COUNT] = {
        [AKA_DSP_PRESET_FLAT] = "Flat",    [AKA_DSP_PRESET_WARM] = "Warm",
        [AKA_DSP_PRESET_BASS] = "Bass+",   [AKA_DSP_PRESET_VOCAL] = "Vocal",
        [AKA_DSP_PRESET_CUSTOM] = "Custom",
    };
    return (unsigned)preset < AKA_DSP_PRESET_COUNT ? NAMES[preset] : "?";
}

// ---------------- start ----------------

// AKA_SESSION_CMD_VOLUME. A value outside 0..100 is refused, not clamped: a
// wrong one must not turn the volume all the way up.
static esp_err_t on_volume(void *ctx, int percent)
{
    (void)ctx;
    return aka_dsp_set_volume(percent);
}

void aka_dsp_start(void)
{
    aka_dsp_hooks_reset(); // before anything can call them
    const int volume = aka_dsp_volume();
    if (aka_dsp_set_volume(volume) == ESP_OK) {
        ESP_LOGI(AKA_DSP_TAG, "vol=%d db=%.1f", volume, (double)aka_dsp_volume_db(volume));
    }
    esp_err_t err = aka_audio_set_process(aka_dsp_process, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(AKA_DSP_TAG, "no equaliser rc=%s", esp_err_to_name(err));
    }
    aka_player_set_volume_handler(on_volume, NULL);
    err = aka_dsp_port_lookup_start();
    if (err == ESP_OK) {
        err = aka_player_set_transform(aka_dsp_transform, NULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(AKA_DSP_TAG, "no replaygain rc=%s", esp_err_to_name(err));
    }
}

void aka_dsp_control_reset(void)
{
    aka_dsp_port_lock();
    settings = DEFAULTS;
    aka_dsp_port_shared_lock();
    shared = (aka_dsp_shared_t){0};
    aka_dsp_port_shared_unlock();
    aka_dsp_port_unlock();
}
