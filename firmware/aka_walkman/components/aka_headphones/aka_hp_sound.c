// The order in here: the preamp goes down before the bands change and up after,
// so that nothing on the way is louder than both ends.
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "aka_hp_sound.h"
#include "aka_settings.h"
#include "esp_log.h"

#define TENTHS 10.0f
#define BAND_SAME 0.01f

static const char *TAG = "hp";

AKA_SETTING(hp_profile, STRING, "", 0, AKA_HP_NAME_BYTES - 1, 0); // in force
AKA_SETTING(hp_preamp, INT, 0, AKA_HP_PREAMP_TENTHS_MIN, AKA_HP_PREAMP_TENTHS_MAX, 0);
// The user's own equaliser, to go back to.
AKA_SETTING(hp_eq_on, BOOL, 1, 0, 1, 0);
AKA_SETTING(hp_eq_pre, INT, AKA_DSP_PRESET_FLAT, 0, AKA_DSP_PRESET_COUNT - 1, 0);
AKA_SETTING(hp_eq_band, STRING, "", 0, AKA_SETTING_STRING_MAX, 0);

// What the equaliser held when the profile went in.
static aka_dsp_band_t applied[AKA_DSP_BANDS];
static bool has_eq; // of the profile in force

static const float FLAT_HZ[AKA_DSP_BANDS] = {32.0f,   64.0f,   125.0f,  250.0f,  500.0f,
                                             1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f};

static void failed(const char *what, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s rc=%s", what, esp_err_to_name(err));
    }
}

void aka_hp_sound_name(char *out, size_t size)
{
    if (aka_settings_get_str("hp_profile", out, size) != ESP_OK) {
        out[0] = '\0';
    }
}

static bool in_force(void)
{
    char name[AKA_HP_NAME_BYTES];
    aka_hp_sound_name(name, sizeof(name));
    return name[0] != '\0';
}

static void remember(void)
{
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        failed("eq band", aka_dsp_eq_band(i, &applied[i]));
    }
    has_eq = true;
}

static bool differs(float a, float b)
{
    return fabsf(a - b) > BAND_SAME;
}

static bool changed_elsewhere(void)
{
    if (aka_dsp_eq_preset() != AKA_DSP_PRESET_CUSTOM) {
        return true;
    }
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        aka_dsp_band_t now = {0};
        if (aka_dsp_eq_band(i, &now) != ESP_OK || differs(now.hz, applied[i].hz)
            || differs(now.gain_db, applied[i].gain_db) || differs(now.q, applied[i].q)) {
            return true;
        }
    }
    return false;
}

static void set_name(const char *name, float preamp_db)
{
    failed("save preamp",
           aka_settings_set_int("hp_preamp", (int32_t)lroundf(preamp_db * TENTHS)));
    failed("save profile", aka_settings_set_str("hp_profile", name));
}

static void keep_own_eq(void)
{
    static char bands[AKA_SETTING_TEXT_MAX]; // one task only
    if (aka_settings_get_str("eq_bands", bands, sizeof(bands)) != ESP_OK) {
        bands[0] = '\0';
    }
    failed("keep eq", aka_settings_set_str("hp_eq_band", bands));
    failed("keep eq", aka_settings_set_int("hp_eq_pre", (int32_t)aka_dsp_eq_preset()));
    failed("keep eq", aka_settings_set_int("hp_eq_on", aka_dsp_eq_enabled() ? 1 : 0));
}

static void flat_bands(void)
{
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        const aka_dsp_band_t flat = {.hz = FLAT_HZ[i], .q = AKA_DSP_Q_DEFAULT};
        failed("eq band", aka_dsp_set_eq_band(i, &flat));
    }
}

static void own_eq_back(void)
{
    static char bands[AKA_SETTING_TEXT_MAX]; // one task only
    int32_t preset = AKA_DSP_PRESET_FLAT;
    int32_t on = 1;
    failed("own eq", aka_settings_get_int("hp_eq_pre", &preset));
    failed("own eq", aka_settings_get_int("hp_eq_on", &on));
    if (aka_settings_get_str("hp_eq_band", bands, sizeof(bands)) != ESP_OK) {
        bands[0] = '\0';
    }
    if (bands[0] == '\0') {
        flat_bands(); // there were none of the user's own
    }
    failed("own eq", aka_settings_set_int("eq_preset", preset));
    if (bands[0] != '\0') {
        failed("own eq", aka_settings_set_str("eq_bands", bands));
    }
    failed("own eq", aka_dsp_set_eq_preset((aka_dsp_preset_t)preset));
    aka_dsp_set_eq_enabled(on != 0);
    has_eq = false;
}

static void profile_eq(const aka_hp_profile_t *profile)
{
    flat_bands();
    for (size_t i = 0; i < profile->bands && i < AKA_DSP_BANDS; i++) {
        failed("eq band", aka_dsp_set_eq_band(i, &profile->band[i]));
    }
    aka_dsp_set_eq_enabled(true);
    remember();
}

void aka_hp_sound_use(const aka_hp_profile_t *profile)
{
    const bool had = in_force();
    const bool eq = profile->bands > 0;
    const float preamp_db = eq || profile->preamp_db < 0.0f ? profile->preamp_db : 0.0f;
    aka_hp_preamp_set(fminf(aka_hp_preamp_db(), preamp_db));
    if (!had) {
        keep_own_eq();
    }
    if (eq) {
        profile_eq(profile);
    } else {
        if (had && has_eq) {
            own_eq_back();
        }
        has_eq = false;
    }
    aka_hp_preamp_set(preamp_db);
    set_name(profile->name, preamp_db);
    ESP_LOGI(TAG, "profile %s preamp=%.1f bands=%u", profile->name, (double)preamp_db,
             (unsigned)profile->bands);
}

void aka_hp_sound_off(void)
{
    if (!in_force()) {
        return;
    }
    aka_hp_preamp_set(fminf(aka_hp_preamp_db(), 0.0f));
    if (has_eq) {
        own_eq_back();
    }
    aka_hp_preamp_set(0.0f);
    set_name("", 0.0f);
    ESP_LOGI(TAG, "profile off");
}

void aka_hp_sound_restore(void)
{
    has_eq = false;
    int32_t tenths = 0;
    if (!in_force() || aka_settings_get_int("hp_preamp", &tenths) != ESP_OK) {
        aka_hp_preamp_set(0.0f);
        return;
    }
    aka_hp_preamp_set((float)tenths / TENTHS);
    if (aka_dsp_eq_preset() == AKA_DSP_PRESET_CUSTOM) {
        remember();
    }
}

void aka_hp_sound_watch(void)
{
    if (!has_eq || !changed_elsewhere()) {
        return;
    }
    // The equaliser is the user's again, so the profile's preamp goes too.
    has_eq = false;
    aka_hp_preamp_set(0.0f);
    set_name("", 0.0f);
    ESP_LOGI(TAG, "profile off: equaliser changed");
}
