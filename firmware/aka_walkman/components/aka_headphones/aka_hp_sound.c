// The order in here: the preamp goes down before the bands change and up after,
// so that nothing on the way is louder than both ends.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "aka_hp_port.h"
#include "aka_hp_sound.h"
#include "aka_settings.h"
#include "esp_log.h"

#define TENTHS 10.0f
#define PREAMP_SAME_DB 0.05f // the factor in use rounds a little

static const char *TAG = "hp";

AKA_SETTING(hp_profile, STRING, "", 0, AKA_HP_NAME_BYTES - 1, 0); // in force
AKA_SETTING(hp_preamp, INT, 0, AKA_HP_PREAMP_TENTHS_MIN, AKA_HP_PREAMP_TENTHS_MAX, 0);
// The user's own equaliser, to go back to.
AKA_SETTING(hp_eq_on, BOOL, 1, 0, 1, 0);
AKA_SETTING(hp_eq_pre, INT, AKA_DSP_PRESET_FLAT, 0, AKA_DSP_PRESET_COUNT - 1, 0);
AKA_SETTING(hp_eq_band, STRING, "", 0, AKA_SETTING_STRING_MAX, 0);
// Whether the equaliser holds a profile's bands instead of the user's.
AKA_SETTING(hp_eq_held, BOOL, 0, 0, 1, 0);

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

static void set_name(const char *name, float preamp_db)
{
    failed("save preamp",
           aka_settings_set_int("hp_preamp", (int32_t)lroundf(preamp_db * TENTHS)));
    failed("save profile", aka_settings_set_str("hp_profile", name));
}

static bool eq_held(void)
{
    int32_t held = 0;
    return aka_settings_get_int("hp_eq_held", &held) == ESP_OK && held != 0;
}

static void set_eq_held(bool held)
{
    failed("keep eq", aka_settings_set_int("hp_eq_held", held ? 1 : 0));
}

static void keep_own_choice(void)
{
    failed("keep eq", aka_settings_set_int("hp_eq_pre", (int32_t)aka_dsp_eq_preset()));
    failed("keep eq", aka_settings_set_int("hp_eq_on", aka_dsp_eq_enabled() ? 1 : 0));
}

static void keep_own_eq(void)
{
    static char bands[AKA_SETTING_TEXT_MAX]; // one task only
    if (aka_settings_get_str("eq_bands", bands, sizeof(bands)) != ESP_OK) {
        bands[0] = '\0';
    }
    failed("keep eq", aka_settings_set_str("hp_eq_band", bands));
    keep_own_choice();
}

// A preset picked over a profile's bands, or the equaliser switched off, is the
// user's to keep. Moved bands are not: they are the profile's with its boosts,
// which without its preamp would be louder than anything the user has had.
static void note_own_choice(void)
{
    if (!eq_held()) {
        return;
    }
    if (aka_dsp_eq_preset() != AKA_DSP_PRESET_CUSTOM) {
        keep_own_choice();
    } else if (!aka_dsp_eq_enabled()) {
        failed("keep eq", aka_settings_set_int("hp_eq_on", 0));
    }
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
    set_eq_held(false);
}

static void profile_eq(const aka_hp_profile_t *profile)
{
    flat_bands();
    for (size_t i = 0; i < profile->bands && i < AKA_DSP_BANDS; i++) {
        failed("eq band", aka_dsp_set_eq_band(i, &profile->band[i]));
    }
    aka_dsp_set_eq_enabled(true);
    set_eq_held(true);
}

// On PCM and on DSD.
static void set_preamp(float db)
{
    aka_hp_preamp_set(db);
    aka_hp_dsd_follow_preamp();
}

void aka_hp_sound_use(const aka_hp_profile_t *profile)
{
    // Never a boost: it would stay when the equaliser is changed, switched off
    // or left out for the track's rate, and then only make things louder.
    const float preamp_db = fminf(profile->preamp_db, 0.0f);
    if (profile->preamp_db > 0.0f) {
        ESP_LOGW(TAG, "profile %s: preamp above 0 dB not applied", profile->name);
    }
    set_preamp(fminf(aka_hp_preamp_db(), preamp_db));
    if (eq_held()) {
        note_own_choice();
    } else {
        keep_own_eq(); // what is in the equaliser now is the user's
    }
    if (profile->bands > 0) {
        profile_eq(profile);
    } else if (eq_held()) {
        own_eq_back();
    }
    // Under sound that did not wait for us the preamp stays where it is lower.
    if (!aka_hp_port_abandoned()) {
        set_preamp(preamp_db);
    }
    set_name(profile->name, aka_hp_preamp_db());
    ESP_LOGI(TAG, "profile %s preamp=%.1f bands=%u", profile->name, (double)preamp_db,
             (unsigned)profile->bands);
}

bool aka_hp_sound_louder(const aka_hp_profile_t *next)
{
    const float next_db = next != NULL ? fminf(next->preamp_db, 0.0f) : 0.0f;
    return next_db > aka_hp_preamp_db() + PREAMP_SAME_DB;
}

void aka_hp_sound_off(void)
{
    if (!in_force()) {
        return;
    }
    if (eq_held()) {
        note_own_choice();
        own_eq_back(); // under the preamp, which goes last
    }
    if (aka_hp_port_abandoned()) {
        return; // it stays in force: taken out at the next look
    }
    set_preamp(0.0f);
    set_name("", 0.0f);
    ESP_LOGI(TAG, "profile off");
}

void aka_hp_sound_restore(void)
{
    int32_t tenths = 0;
    if (!in_force() || aka_settings_get_int("hp_preamp", &tenths) != ESP_OK) {
        set_preamp(0.0f);
        return;
    }
    set_preamp(fminf((float)tenths / TENTHS, 0.0f));
}
