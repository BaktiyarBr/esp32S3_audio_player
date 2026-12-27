// Headphone profiles: /sdcard/.aka/profiles.json and AutoEq ParametricEQ.txt
// (docs/profiles.md). Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_cs43131.h"
#include "aka_dsp.h"
#include "esp_err.h"

#define AKA_HP_NAME_BYTES 64 // with the terminator
#define AKA_HP_PROFILES_MAX 32
#define AKA_HP_JSON_MAX_BYTES (64 * 1024)
#define AKA_HP_AUTOEQ_MAX_BYTES (16 * 1024)

// The file's preamp is applied by aka_headphones itself. A value beyond the
// limit is nonsense, one inside it is clamped to what can be applied.
#define AKA_HP_PREAMP_MIN_DB (-24.0f)
#define AKA_HP_PREAMP_MAX_DB AKA_DSP_PREAMP_MAX_DB
#define AKA_HP_NONSENSE_DB 100.0f
#define AKA_HP_NONSENSE_HZ 1000000.0f
#define AKA_HP_NONSENSE_Q 1000.0f

typedef struct {
    char name[AKA_HP_NAME_BYTES];
    float ohm_min; // the impedance range; 0 and 0: none
    float ohm_max;
    bool has_gain;
    aka_cs43131_gain_t gain;
    float preamp_db;
    size_t bands; // of `band`, 0: no equaliser
    aka_dsp_band_t band[AKA_DSP_BANDS];
} aka_hp_profile_t;

typedef struct {
    size_t count;
    aka_hp_profile_t item[AKA_HP_PROFILES_MAX];
    // The file it was read from holds more than the list does.
    bool lossy;
} aka_hp_list_t;

// A name a profile may have: not empty, fits, no control characters.
bool aka_hp_name_valid(const char *name);
// Clamps the values of a band to what aka_dsp accepts. false: nonsense (not a
// number, huge, or a frequency or Q of 0 or less).
bool aka_hp_band_accept(aka_dsp_band_t *band);
// Likewise for the preamp.
bool aka_hp_preamp_accept(float *db);
bool aka_hp_range_contains(const aka_hp_profile_t *profile, float ohm);

const aka_hp_profile_t *aka_hp_list_find(const aka_hp_list_t *list, const char *name);
// Adds `profile`, or replaces the one of its name, which keeps its range and
// gain if `profile` has none. ESP_ERR_NO_MEM with a full list.
esp_err_t aka_hp_list_put(aka_hp_list_t *list, const aka_hp_profile_t *profile);

// The profile for a load of `ohm`: of those whose range holds it, the one named
// first in `preferred` (names, one a line), else the first. NULL: none.
const aka_hp_profile_t *aka_hp_list_select(const aka_hp_list_t *list, float ohm,
                                           const char *preferred);
// `preferred` with `name` moved to the front; names that no longer fit drop off.
void aka_hp_prefer(const char *preferred, const char *name, char *out, size_t size);

// ESP_ERR_INVALID_ARG: not a profiles file. A profile with nonsense values is
// left out with a warning; more than 10 bands are cut to the first 10.
esp_err_t aka_hp_profiles_parse(const char *text, aka_hp_list_t *out);
// The file's text. ESP_ERR_NO_MEM: it does not fit.
esp_err_t aka_hp_profiles_print(const aka_hp_list_t *list, char *out, size_t size);
// AutoEq ParametricEQ.txt. Sets name, preamp and bands. ESP_ERR_INVALID_ARG: a
// broken line, nonsense values, or nothing to use.
esp_err_t aka_hp_autoeq_parse(const char *text, const char *name, aka_hp_profile_t *out);
// The profile name for a file: its name without folders and extension.
esp_err_t aka_hp_name_of_path(const char *path, char *out, size_t size);
