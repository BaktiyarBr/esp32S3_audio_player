// "Preamp: -6.2 dB" and "Filter 1: ON PK Fc 105 Hz Gain 6.4 dB Q 0.70".
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_hp_profile.h"
#include "esp_log.h"

#define LINE_BYTES 160
#define TYPE_BYTES 8

static const char *TAG = "hp";

typedef struct {
    size_t filters; // peaking filters that are on
    size_t skipped; // filters of a kind the equaliser does not have
    bool preamp;
} seen_t;

static const char *skip_space(const char *at)
{
    while (*at == ' ' || *at == '\t') {
        at++;
    }
    return at;
}

// Takes `word` off the front of `*at`, whatever its case.
static bool take(const char **at, const char *word)
{
    const char *from = skip_space(*at);
    const size_t length = strlen(word);
    if (strncasecmp(from, word, length) != 0) {
        return false;
    }
    *at = from + length;
    return true;
}

static bool number(const char **at, float *out)
{
    const char *from = skip_space(*at);
    char *end = NULL;
    *out = strtof(from, &end);
    if (end == from) {
        return false;
    }
    *at = end;
    return true;
}

static esp_err_t preamp_line(const char *at, aka_hp_profile_t *out, seen_t *seen)
{
    float db = 0.0f;
    if (!number(&at, &db) || !aka_hp_preamp_accept(&db)) {
        return ESP_ERR_INVALID_ARG;
    }
    out->preamp_db = db;
    seen->preamp = true;
    return ESP_OK;
}

static void type_of(const char **at, char type[TYPE_BYTES])
{
    const char *from = skip_space(*at);
    size_t length = 0;
    while (isalnum((unsigned char)from[length]) && length + 1 < TYPE_BYTES) {
        type[length] = from[length];
        length++;
    }
    type[length] = '\0';
    *at = from + length;
}

static esp_err_t filter_line(const char *at, aka_hp_profile_t *out, seen_t *seen)
{
    char *end = NULL;
    (void)strtol(at, &end, 10); // the filter's number
    at = end;
    if (!take(&at, ":")) {
        return ESP_ERR_INVALID_ARG;
    }
    if (take(&at, "OFF")) {
        return ESP_OK;
    }
    if (!take(&at, "ON")) {
        return ESP_ERR_INVALID_ARG;
    }
    char type[TYPE_BYTES];
    type_of(&at, type);
    if (strcasecmp(type, "PK") != 0 && strcasecmp(type, "PEQ") != 0) {
        seen->skipped++;
        return ESP_OK;
    }
    aka_dsp_band_t band = {0};
    if (!take(&at, "Fc") || !number(&at, &band.hz) || !take(&at, "Hz") || !take(&at, "Gain")
        || !number(&at, &band.gain_db) || !take(&at, "dB") || !take(&at, "Q")
        || !number(&at, &band.q) || !aka_hp_band_accept(&band)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (seen->filters < AKA_DSP_BANDS) {
        out->band[seen->filters] = band;
        out->bands = seen->filters + 1;
    }
    seen->filters++;
    return ESP_OK;
}

static esp_err_t one_line(const char *line, aka_hp_profile_t *out, seen_t *seen)
{
    const char *at = line;
    if (take(&at, "Preamp:")) {
        return preamp_line(at, out, seen);
    }
    if (take(&at, "Filter")) {
        return filter_line(at, out, seen);
    }
    return ESP_OK; // comments and whatever else
}

// The next line of `*text` into `line`. false: there is none, or it is too long.
static bool next_line(const char **text, char *line, bool *too_long)
{
    const char *from = *text;
    if (*from == '\0') {
        return false;
    }
    const size_t length = strcspn(from, "\r\n");
    *too_long = length >= LINE_BYTES;
    if (*too_long) {
        return false;
    }
    memcpy(line, from, length);
    line[length] = '\0';
    from += length;
    *text = from + strspn(from, "\r\n");
    return true;
}

esp_err_t aka_hp_autoeq_parse(const char *text, const char *name, aka_hp_profile_t *out)
{
    if (text == NULL || out == NULL || !aka_hp_name_valid(name)) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = (aka_hp_profile_t){0};
    snprintf(out->name, sizeof(out->name), "%s", name);
    if (strncmp(text, "\xEF\xBB\xBF", 3) == 0) {
        text += 3; // a byte order mark
    }
    seen_t seen = {0};
    char line[LINE_BYTES];
    bool too_long = false;
    while (next_line(&text, line, &too_long)) {
        const esp_err_t err = one_line(line, out, &seen);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (too_long || (seen.filters == 0 && !seen.preamp)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (seen.filters > AKA_DSP_BANDS) {
        ESP_LOGW(TAG, "profile %s: %u filters, first %d used", name, (unsigned)seen.filters,
                 AKA_DSP_BANDS);
    }
    if (seen.skipped > 0) {
        ESP_LOGW(TAG, "profile %s: %u filters that are not peaking skipped", name,
                 (unsigned)seen.skipped);
    }
    return ESP_OK;
}
