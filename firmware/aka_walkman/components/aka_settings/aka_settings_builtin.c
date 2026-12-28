// The player's own settings: what they are, how they take effect, and how a
// change made elsewhere (console, knob) is noticed. Plain C, tested on the
// host.
#include <stdatomic.h>
#include <string.h>

#include "aka_cs43131.h"
#include "aka_dsp.h"
#include "aka_lcd.h"
#include "aka_player.h"
#include "aka_queue.h"
#include "aka_settings_builtin.h"
#include "aka_settings_eq.h"
#include "aka_settings_port.h"
#include "aka_settings_priv.h"
#include "esp_log.h"

#define TAG AKA_SETTINGS_TAG
#define RETRY_EVERY 10 // observe calls between two tries of what failed

// A missing or damaged volume reads as the default, never as something louder.
AKA_SETTING(volume, INT, AKA_DSP_VOLUME_DEFAULT, 0, AKA_DSP_VOLUME_MAX, 0);
AKA_SETTING(gain, INT, AKA_CS43131_GAIN_HIGH, AKA_CS43131_GAIN_LOW, AKA_CS43131_GAIN_HIGH, 0);
AKA_SETTING(eq_on, BOOL, 1, 0, 1, 0);
AKA_SETTING(eq_preset, INT, AKA_DSP_PRESET_FLAT, 0, AKA_DSP_PRESET_COUNT - 1, 0);
AKA_SETTING(eq_bands, STRING, "", 0, AKA_SETTING_STRING_MAX, 0);
AKA_SETTING(rg, INT, AKA_DSP_RG_OFF, 0, AKA_DSP_RG_COUNT - 1, 0);
AKA_SETTING(shuffle, BOOL, 0, 0, 1, 0);
AKA_SETTING(repeat, INT, AKA_REPEAT_OFF, AKA_REPEAT_OFF, AKA_REPEAT_ALL, 0);
AKA_SETTING(gapless, BOOL, 1, 0, 1, 0);
AKA_SETTING(backlight, INT, AKA_LCD_BACKLIGHT_DEFAULT, 0, AKA_LCD_BACKLIGHT_MAX, 0);
AKA_SETTING(bl_timeout, INT, 10, 0, 600, 0); // seconds, for ticket 027
AKA_SETTING(contrast, INT, AKA_LCD_CONTRAST_DEFAULT, 0, AKA_LCD_CONTRAST_MAX, 0);
AKA_SETTING(autooff, INT, 0, 0, 60, 0); // minutes, 0: never; for ticket 027
AKA_SETTING(resume, BOOL, 1, 0, 1, 0);
AKA_SETTING(language, STRING, "en", 1, 7, 0);

// Whether gapless is on: the player has no way to ask.
static atomic_bool gapless_on = true;

void aka_settings_gapless_was(bool on)
{
    atomic_store(&gapless_on, on);
}

static int get_volume(void)
{
    return aka_dsp_volume();
}
static int get_eq_on(void)
{
    return aka_dsp_eq_enabled();
}
static int get_preset(void)
{
    return (int)aka_dsp_eq_preset();
}
static int get_rg(void)
{
    return (int)aka_dsp_rg_mode();
}
static int get_shuffle(void)
{
    return aka_queue_shuffle();
}
static int get_repeat(void)
{
    return (int)aka_queue_repeat();
}
static int get_gapless(void)
{
    return atomic_load(&gapless_on);
}

static esp_err_t set_volume(int value)
{
    return aka_dsp_set_volume(value);
}
static esp_err_t set_gain(int value)
{
    return aka_cs43131_set_gain((aka_cs43131_gain_t)value);
}

static esp_err_t set_eq_on(int value)
{
    aka_dsp_set_eq_enabled(value != 0);
    return ESP_OK;
}

static esp_err_t set_preset(int value)
{
    return aka_dsp_set_eq_preset((aka_dsp_preset_t)value);
}

static esp_err_t set_rg(int value)
{
    return aka_dsp_set_rg_mode((aka_dsp_rg_mode_t)value);
}

static esp_err_t set_shuffle(int value)
{
    if (aka_queue_shuffle() != (value != 0)) { // an order is not shuffled twice
        aka_queue_set_shuffle(value != 0, aka_settings_port_random());
    }
    return ESP_OK;
}

static esp_err_t set_repeat(int value)
{
    aka_queue_set_repeat((aka_repeat_t)value);
    return ESP_OK;
}

static esp_err_t set_gapless(int value)
{
    const esp_err_t err = aka_player_set_gapless(value != 0);
    if (err == ESP_OK) {
        atomic_store(&gapless_on, value != 0);
    }
    return err;
}

static esp_err_t set_backlight(int value)
{
    return aka_lcd_set_backlight(value);
}
static esp_err_t set_contrast(int value)
{
    return aka_lcd_set_contrast(value);
}

// In the order in which they are applied at boot.
static const struct {
    const char *key;
    int (*get)(void); // NULL: cannot be changed or read elsewhere
    esp_err_t (*set)(int value);
} LIVE[] = {
    {"gain", NULL, set_gain},
    {"volume", get_volume, set_volume},
    {"eq_on", get_eq_on, set_eq_on},
    {"eq_preset", get_preset, set_preset},
    {"rg", get_rg, set_rg},
    {"shuffle", get_shuffle, set_shuffle},
    {"repeat", get_repeat, set_repeat},
    {"gapless", get_gapless, set_gapless},
    {"backlight", NULL, set_backlight},
    {"contrast", NULL, set_contrast},
};

#define LIVE_COUNT (sizeof(LIVE) / sizeof(LIVE[0]))

// Behind the control lock.
static struct {
    int seen[LIVE_COUNT]; // the value in effect when last looked at
    bool pending[LIVE_COUNT];
    char bands[AKA_SETTING_TEXT_MAX]; // the custom bands as last seen
    unsigned passes;
} state;

static void apply(size_t index)
{
    const esp_err_t err = LIVE[index].set((int)aka_settings_int(LIVE[index].key, 0));
    state.pending[index] = err != ESP_OK;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "apply key=%s rc=%s", LIVE[index].key, esp_err_to_name(err));
    }
    if (LIVE[index].get != NULL) {
        state.seen[index] = LIVE[index].get();
    }
}

static void apply_key(const char *key)
{
    for (size_t i = 0; i < LIVE_COUNT; i++) {
        if (strcmp(LIVE[i].key, key) == 0) {
            apply(i);
        }
    }
}

// The saved bands become the custom preset; the saved preset stays chosen.
static void apply_bands(void)
{
    static char text[AKA_SETTING_TEXT_MAX]; // behind the control lock
    if (aka_settings_get_str("eq_bands", text, sizeof(text)) != ESP_OK || text[0] == '\0') {
        return;
    }
    const esp_err_t err = aka_settings_eq_apply(text);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "bad value key=eq_bands");
        return;
    }
    if (!aka_settings_eq_print(state.bands, sizeof(state.bands))) {
        state.bands[0] = '\0';
    }
    apply_key("eq_preset");
}

void aka_settings_builtin_apply(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_CONTROL);
    apply_bands();
    for (size_t i = 0; i < LIVE_COUNT; i++) {
        apply(i);
    }
    ESP_LOGI(TAG, "restored volume=%d", aka_dsp_volume());
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_CONTROL);
}

bool aka_settings_builtin_accepts(const char *key, const char *value)
{
    return strcmp(key, "eq_bands") != 0 || value[0] == '\0' || aka_settings_eq_valid(value);
}

// The caller holds the control lock.
void aka_settings_builtin_changed(const char *key)
{
    if (strcmp(key, "eq_bands") == 0) {
        apply_bands();
    } else {
        apply_key(key);
    }
}

// What was set elsewhere is stored; control lock held.
static void look(size_t index, bool retry)
{
    const int live = LIVE[index].get != NULL ? LIVE[index].get() : state.seen[index];
    if (live != state.seen[index]) {
        state.seen[index] = live;
        state.pending[index] = false; // the user's own choice wins
        (void)aka_settings_record_int(LIVE[index].key, live); // a failure is logged there
    } else if (state.pending[index] && retry) {
        apply(index);
    }
}

static void look_at_bands(void)
{
    static char text[AKA_SETTING_TEXT_MAX]; // behind the control lock
    if (aka_dsp_eq_preset() != AKA_DSP_PRESET_CUSTOM || !aka_settings_eq_print(text, sizeof(text))
        || strcmp(text, state.bands) == 0) {
        return;
    }
    memcpy(state.bands, text, sizeof(state.bands));
    (void)aka_settings_record_str("eq_bands", text);
}

void aka_settings_builtin_observe(void)
{
    aka_settings_port_lock(AKA_SETTINGS_LOCK_CONTROL);
    const bool retry = ++state.passes % RETRY_EVERY == 0;
    for (size_t i = 0; i < LIVE_COUNT; i++) {
        look(i, retry);
    }
    look_at_bands();
    aka_settings_port_unlock(AKA_SETTINGS_LOCK_CONTROL);
}

void aka_settings_builtin_reset(void)
{
    memset(&state, 0, sizeof(state));
    atomic_store(&gapless_on, true);
}
