// The profiles file, the list in memory and which profile a load gets.
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "aka_hp_json.h"
#include "aka_hp_measure.h"
#include "aka_hp_profile.h"
#include "esp_log.h"

#define KEY_BYTES 16

static const char *TAG = "hp";

bool aka_hp_name_valid(const char *name)
{
    if (name == NULL || name[0] == '\0' || strlen(name) >= AKA_HP_NAME_BYTES) {
        return false;
    }
    for (const char *at = name; *at != '\0'; at++) {
        if ((unsigned char)*at < 0x20 || *at == 0x7F) {
            return false;
        }
    }
    return true;
}

static bool sane(float value, float limit)
{
    return isfinite(value) && fabsf(value) <= limit;
}

static float clamp(float value, float min, float max)
{
    return fminf(fmaxf(value, min), max);
}

bool aka_hp_band_accept(aka_dsp_band_t *band)
{
    if (!sane(band->hz, AKA_HP_NONSENSE_HZ) || band->hz <= 0.0f
        || !sane(band->gain_db, AKA_HP_NONSENSE_DB) || !sane(band->q, AKA_HP_NONSENSE_Q)
        || band->q <= 0.0f) {
        return false;
    }
    band->hz = clamp(band->hz, AKA_DSP_HZ_MIN, AKA_DSP_HZ_MAX);
    band->gain_db = clamp(band->gain_db, -AKA_DSP_GAIN_MAX_DB, AKA_DSP_GAIN_MAX_DB);
    band->q = clamp(band->q, AKA_DSP_Q_MIN, AKA_DSP_Q_MAX);
    return true;
}

bool aka_hp_preamp_accept(float *db)
{
    if (!sane(*db, AKA_HP_NONSENSE_DB)) {
        return false;
    }
    *db = clamp(*db, AKA_HP_PREAMP_MIN_DB, AKA_HP_PREAMP_MAX_DB);
    return true;
}

bool aka_hp_range_contains(const aka_hp_profile_t *profile, float ohm)
{
    return profile->ohm_max > 0.0f && ohm >= profile->ohm_min && ohm <= profile->ohm_max;
}

// ---------------- the list ----------------

const aka_hp_profile_t *aka_hp_list_find(const aka_hp_list_t *list, const char *name)
{
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->item[i].name, name) == 0) {
            return &list->item[i];
        }
    }
    return NULL;
}

esp_err_t aka_hp_list_put(aka_hp_list_t *list, const aka_hp_profile_t *profile)
{
    const aka_hp_profile_t *old = aka_hp_list_find(list, profile->name);
    if (old == NULL) {
        if (list->count >= AKA_HP_PROFILES_MAX) {
            return ESP_ERR_NO_MEM;
        }
        list->item[list->count++] = *profile;
        return ESP_OK;
    }
    aka_hp_profile_t next = *profile;
    if (next.ohm_max <= 0.0f) {
        next.ohm_min = old->ohm_min;
        next.ohm_max = old->ohm_max;
    }
    if (!next.has_gain) {
        next.has_gain = old->has_gain;
        next.gain = old->gain;
    }
    list->item[old - list->item] = next;
    return ESP_OK;
}

// The place of `name` in `preferred`, 0 first; SIZE_MAX: not there.
static size_t rank(const char *preferred, const char *name)
{
    const size_t length = strlen(name);
    size_t at = 0;
    while (*preferred != '\0') {
        const size_t line = strcspn(preferred, "\n");
        if (line == length && memcmp(preferred, name, length) == 0) {
            return at;
        }
        preferred += line;
        preferred += *preferred == '\n';
        at++;
    }
    return SIZE_MAX;
}

const aka_hp_profile_t *aka_hp_list_select(const aka_hp_list_t *list, float ohm,
                                           const char *preferred)
{
    const aka_hp_profile_t *best = NULL;
    size_t best_rank = SIZE_MAX;
    for (size_t i = 0; i < list->count; i++) {
        const aka_hp_profile_t *profile = &list->item[i];
        if (!aka_hp_range_contains(profile, ohm)) {
            continue;
        }
        const size_t at = preferred != NULL ? rank(preferred, profile->name) : SIZE_MAX;
        if (best == NULL || at < best_rank) {
            best = profile;
            best_rank = at;
        }
    }
    return best;
}

void aka_hp_prefer(const char *preferred, const char *name, char *out, size_t size)
{
    int used = snprintf(out, size, "%s", name);
    if (used < 0 || (size_t)used >= size) {
        out[0] = '\0';
        return;
    }
    while (*preferred != '\0') {
        const size_t line = strcspn(preferred, "\n");
        const bool repeat = line == strlen(name) && memcmp(preferred, name, line) == 0;
        if (line > 0 && !repeat && (size_t)used + 1 + line < size) {
            out[used++] = '\n';
            memcpy(out + used, preferred, line);
            used += (int)line;
            out[used] = '\0';
        }
        preferred += line;
        preferred += *preferred == '\n';
    }
}

// ---------------- reading the file ----------------

// Goes through the members of an object or an array. `*first` starts true.
static bool more(aka_hp_json_t *json, char close, bool *first)
{
    if (json->failed || aka_hp_json_take(json, close)) {
        return false;
    }
    if (!*first) {
        aka_hp_json_expect(json, ',');
    }
    *first = false;
    return !json->failed;
}

static void member(aka_hp_json_t *json, char key[KEY_BYTES])
{
    aka_hp_json_string(json, key, KEY_BYTES);
    aka_hp_json_expect(json, ':');
}

static void read_band(aka_hp_json_t *json, aka_hp_profile_t *profile, size_t *bands, bool *good)
{
    aka_dsp_band_t band = {.q = AKA_DSP_Q_DEFAULT};
    char key[KEY_BYTES];
    bool first = true;
    aka_hp_json_expect(json, '{');
    while (more(json, '}', &first)) {
        member(json, key);
        if (strcmp(key, "freq") == 0) {
            band.hz = aka_hp_json_number(json);
        } else if (strcmp(key, "gain") == 0) {
            band.gain_db = aka_hp_json_number(json);
        } else if (strcmp(key, "q") == 0) {
            band.q = aka_hp_json_number(json);
        } else {
            aka_hp_json_skip(json);
        }
    }
    if (!aka_hp_band_accept(&band)) {
        *good = false;
    } else if (*bands < AKA_DSP_BANDS) {
        profile->band[*bands] = band;
        profile->bands = *bands + 1;
    }
    (*bands)++;
}

static void read_bands(aka_hp_json_t *json, aka_hp_profile_t *profile, size_t *bands, bool *good)
{
    bool first = true;
    aka_hp_json_expect(json, '[');
    while (more(json, ']', &first)) {
        read_band(json, profile, bands, good);
    }
}

static void read_range(aka_hp_json_t *json, aka_hp_profile_t *profile, bool *good)
{
    aka_hp_json_expect(json, '[');
    profile->ohm_min = aka_hp_json_number(json);
    aka_hp_json_expect(json, ',');
    profile->ohm_max = aka_hp_json_number(json);
    aka_hp_json_expect(json, ']');
    if (!sane(profile->ohm_min, AKA_HP_NONSENSE_HZ) || !sane(profile->ohm_max, AKA_HP_NONSENSE_HZ)
        || profile->ohm_min < 0.0f || profile->ohm_max < profile->ohm_min) {
        *good = false;
    }
}

static void read_gain(aka_hp_json_t *json, aka_hp_profile_t *profile, bool *good)
{
    char name[KEY_BYTES];
    aka_hp_json_string(json, name, sizeof(name));
    for (int gain = AKA_CS43131_GAIN_LOW; gain <= AKA_CS43131_GAIN_HIGH; gain++) {
        if (strcmp(name, aka_hp_gain_name((aka_cs43131_gain_t)gain)) == 0) {
            profile->has_gain = true;
            profile->gain = (aka_cs43131_gain_t)gain;
            return;
        }
    }
    *good = false;
}

static void read_field(aka_hp_json_t *json, const char *key, aka_hp_profile_t *profile,
                       size_t *bands, bool *good)
{
    if (strcmp(key, "name") == 0) {
        char name[AKA_HP_NAME_BYTES + 1]; // one over: too long shows
        aka_hp_json_string(json, name, sizeof(name));
        if (aka_hp_name_valid(name)) {
            memcpy(profile->name, name, strlen(name) + 1);
        }
    } else if (strcmp(key, "impedance") == 0) {
        read_range(json, profile, good);
    } else if (strcmp(key, "gain") == 0) {
        read_gain(json, profile, good);
    } else if (strcmp(key, "preamp") == 0) {
        profile->preamp_db = aka_hp_json_number(json);
        *good = aka_hp_preamp_accept(&profile->preamp_db) && *good;
    } else if (strcmp(key, "bands") == 0) {
        read_bands(json, profile, bands, good);
    } else {
        aka_hp_json_skip(json);
    }
}

static void read_profile(aka_hp_json_t *json, aka_hp_list_t *list)
{
    aka_hp_profile_t profile = {0};
    size_t bands = 0;
    bool good = true;
    bool first = true;
    char key[KEY_BYTES];
    aka_hp_json_expect(json, '{');
    while (more(json, '}', &first)) {
        member(json, key);
        read_field(json, key, &profile, &bands, &good);
    }
    if (json->failed) {
        return;
    }
    if (!good || profile.name[0] == '\0') {
        ESP_LOGW(TAG, "profile %u left out: bad values", (unsigned)list->count);
        list->lossy = true;
        return;
    }
    if (bands > AKA_DSP_BANDS) {
        ESP_LOGW(TAG, "profile %s: %u filters, first %d used", profile.name, (unsigned)bands,
                 AKA_DSP_BANDS);
        list->lossy = true;
    }
    if (aka_hp_list_find(list, profile.name) != NULL) {
        list->lossy = true; // two of one name: only the later one is kept
    }
    if (aka_hp_list_put(list, &profile) != ESP_OK) {
        ESP_LOGW(TAG, "profile %s left out: more than %d", profile.name, AKA_HP_PROFILES_MAX);
        list->lossy = true;
    }
}

esp_err_t aka_hp_profiles_parse(const char *text, aka_hp_list_t *out)
{
    if (text == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    out->count = 0;
    out->lossy = false;
    aka_hp_json_t json = {.at = text};
    char key[KEY_BYTES];
    bool first = true;
    bool found = false;
    aka_hp_json_expect(&json, '{');
    while (more(&json, '}', &first)) {
        member(&json, key);
        if (strcmp(key, "profiles") != 0) {
            aka_hp_json_skip(&json);
            continue;
        }
        found = true;
        bool start = true;
        aka_hp_json_expect(&json, '[');
        while (more(&json, ']', &start)) {
            read_profile(&json, out);
        }
    }
    aka_hp_json_end(&json);
    if (json.failed || !found) {
        out->count = 0;
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

// ---------------- writing it ----------------

typedef struct {
    char *out;
    size_t size;
    size_t used;
    bool full;
} writer_t;

static void put(writer_t *writer, const char *format, ...) __attribute__((format(printf, 2, 3)));

static void put(writer_t *writer, const char *format, ...)
{
    if (writer->full) {
        return;
    }
    va_list args;
    va_start(args, format);
    const size_t room = writer->size - writer->used;
    const int length = vsnprintf(writer->out + writer->used, room, format, args);
    va_end(args);
    writer->full = length < 0 || (size_t)length >= room;
    writer->used += writer->full ? 0 : (size_t)length;
}

static void put_string(writer_t *writer, const char *text)
{
    put(writer, "\"");
    for (; *text != '\0'; text++) {
        put(writer, *text == '"' || *text == '\\' ? "\\%c" : "%c", *text);
    }
    put(writer, "\"");
}

static void put_profile(writer_t *writer, const aka_hp_profile_t *profile)
{
    put(writer, "  {\"name\": ");
    put_string(writer, profile->name);
    if (profile->ohm_max > 0.0f) {
        put(writer, ", \"impedance\": [%g, %g]", (double)profile->ohm_min,
            (double)profile->ohm_max);
    }
    if (profile->has_gain) {
        put(writer, ", \"gain\": \"%s\"", aka_hp_gain_name(profile->gain));
    }
    put(writer, ", \"preamp\": %g, \"bands\": [", (double)profile->preamp_db);
    for (size_t i = 0; i < profile->bands; i++) {
        put(writer, "%s\n    {\"freq\": %g, \"gain\": %g, \"q\": %g}", i > 0 ? "," : "",
            (double)profile->band[i].hz, (double)profile->band[i].gain_db,
            (double)profile->band[i].q);
    }
    put(writer, "]}");
}

esp_err_t aka_hp_profiles_print(const aka_hp_list_t *list, char *out, size_t size)
{
    writer_t writer = {.out = out, .size = size};
    put(&writer, "{\"profiles\": [\n");
    for (size_t i = 0; i < list->count; i++) {
        put_profile(&writer, &list->item[i]);
        put(&writer, "%s\n", i + 1 < list->count ? "," : "");
    }
    put(&writer, "]}\n");
    return writer.full ? ESP_ERR_NO_MEM : ESP_OK;
}

esp_err_t aka_hp_name_of_path(const char *path, char *out, size_t size)
{
    const char *slash = strrchr(path, '/');
    const char *name = slash != NULL ? slash + 1 : path;
    const char *dot = strrchr(name, '.');
    const size_t length = dot != NULL && dot != name ? (size_t)(dot - name) : strlen(name);
    if (length == 0 || length >= size || length >= AKA_HP_NAME_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(out, name, length);
    out[length] = '\0';
    return aka_hp_name_valid(out) ? ESP_OK : ESP_ERR_INVALID_ARG;
}
