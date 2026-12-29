// How a value is shown and how the knob changes it. Plain C, tested on the
// host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_screen_settings_priv.h"
#include "aka_str.h"

#define BACKLIGHT_STEP 10
#define CONTRAST_STEP 2
// Outside this the display cannot be read; the console takes any value.
#define CONTRAST_MENU_MIN 30
#define CONTRAST_MENU_MAX 90

static const char *const PRESETS[] = {"eq.flat", "eq.warm", "eq.bass", "eq.vocal", "eq.custom"};
static const char *const GAINS[] = {"value.low", "value.mid", "value.high"};
static const char *const RG_MODES[] = {"value.off", "value.rg_track", "value.rg_album"};
static const char *const LOOKS[] = {"value.cassette", "value.loud"};
static const char *const MOTIONS[] = {"value.auto", "value.on", "value.off"};
static const int32_t AUTOOFF_MINUTES[] = {0, 5, 15, 30, 60};

#define COUNT(array) ((int32_t)(sizeof(array) / sizeof((array)[0])))

// The settings whose numbers stand for words.
static const struct {
    const char *key;
    const char *const *words;
    int32_t count;
} WORDS[] = {
    {"look", LOOKS, COUNT(LOOKS)},          {"motion", MOTIONS, COUNT(MOTIONS)},
    {"eq_preset", PRESETS, COUNT(PRESETS)}, {"gain", GAINS, COUNT(GAINS)},
    {"rg", RG_MODES, COUNT(RG_MODES)},
};

static const char *word_for(const char *key, int32_t value)
{
    for (int32_t i = 0; i < COUNT(WORDS); i++) {
        if (strcmp(WORDS[i].key, key) == 0 && value >= 0 && value < WORDS[i].count) {
            return aka_str(WORDS[i].words[value]);
        }
    }
    return NULL;
}

static void print_int(const char *key, int32_t value, char *out, size_t size)
{
    const char *word = word_for(key, value);
    if (word != NULL) {
        snprintf(out, size, "%s", word);
    } else if (strcmp(key, "autooff") == 0 && value == 0) {
        snprintf(out, size, "%s", aka_str("value.off"));
    } else if (strcmp(key, "autooff") == 0) {
        snprintf(out, size, "%" PRId32 "%s", value, aka_str("value.minutes"));
    } else if (strcmp(key, "backlight") == 0) {
        snprintf(out, size, "%" PRId32 "%%", value);
    } else {
        snprintf(out, size, "%" PRId32, value);
    }
}

void aka_screen_settings_value(const char *target, char *out, size_t size)
{
    out[0] = '\0';
    const aka_setting_t *setting = aka_settings_find(target);
    if (setting == NULL) {
        return;
    }
    if (setting->type == AKA_SETTING_STRING || (setting->flags & AKA_SETTING_SECRET)) {
        (void)aka_settings_show(target, out, size); // cut off if it does not fit
        return;
    }
    int32_t value = 0;
    if (aka_settings_get_int(target, &value) != ESP_OK) {
        return;
    }
    if (setting->type == AKA_SETTING_BOOL) {
        snprintf(out, size, "%s", aka_str(value != 0 ? "value.on" : "value.off"));
    } else {
        print_int(target, value, out, size);
    }
}

static int32_t clamp(int64_t value, int32_t min, int32_t max)
{
    if (value < min) {
        return min;
    }
    return value > max ? max : (int32_t)value;
}

// The next of the offered times; a time between two of them counts as the lower.
static int32_t step_autooff(int32_t value, int steps)
{
    int32_t at = 0;
    while (at + 1 < COUNT(AUTOOFF_MINUTES) && AUTOOFF_MINUTES[at + 1] <= value) {
        at++;
    }
    return AUTOOFF_MINUTES[clamp((int64_t)at + steps, 0, COUNT(AUTOOFF_MINUTES) - 1)];
}

int32_t aka_screen_settings_step(const aka_setting_t *setting, int32_t value, int steps)
{
    if (strcmp(setting->key, "autooff") == 0) {
        return step_autooff(value, steps);
    }
    if (strcmp(setting->key, "backlight") == 0) {
        return clamp((int64_t)value + (int64_t)steps * BACKLIGHT_STEP, setting->min, setting->max);
    }
    if (strcmp(setting->key, "contrast") == 0) {
        return clamp((int64_t)value + (int64_t)steps * CONTRAST_STEP, CONTRAST_MENU_MIN,
                     CONTRAST_MENU_MAX);
    }
    return clamp((int64_t)value + steps, setting->min, setting->max);
}
