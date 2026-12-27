#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_scrobble_api.h"
#include "aka_scrobble_port.h"

#define LB_URL "https://api.listenbrainz.org"
#define LASTFM_URL "https://ws.audioscrobbler.com"
#define LB_PATH "/1/submit-listens"
#define LASTFM_PATH "/2.0/"
#define CLIENT "aka_walkman"
// Per entry: artist, track, timestamp, album, duration; and method, key, session.
#define ENTRY_PARAMS 5
#define COMMON_PARAMS 3
#define NAME_BYTES 24
#define NUMBER_BYTES 24

unsigned aka_scrobble_configured(const aka_scrobble_config_t *config)
{
    unsigned services = config->lb_token[0] != '\0' ? AKA_SCROBBLE_LB : 0;
    if (config->lastfm_session[0] != '\0' && config->lastfm_key[0] != '\0'
        && config->lastfm_secret[0] != '\0') {
        services |= AKA_SCROBBLE_LASTFM;
    }
    return services;
}

const char *aka_scrobble_service_name(unsigned service)
{
    return service == AKA_SCROBBLE_LB ? "lb" : "lastfm";
}

void aka_scrobble_url(const aka_scrobble_config_t *config, unsigned service, char *out,
                      size_t size)
{
    const bool lb = service == AKA_SCROBBLE_LB;
    const char *base = config->url[0] != '\0' ? config->url : lb ? LB_URL : LASTFM_URL;
    size_t length = strlen(base);
    while (length > 0 && base[length - 1] == '/') {
        length--;
    }
    snprintf(out, size, "%.*s%s", (int)length, base, lb ? LB_PATH : LASTFM_PATH);
}

static int by_name(const void *left, const void *right)
{
    return strcmp(((const aka_scrobble_param_t *)left)->name,
                  ((const aka_scrobble_param_t *)right)->name);
}

// Appends at `*used`; false if it does not fit.
static bool add(char *out, size_t size, size_t *used, const char *text)
{
    const size_t length = strlen(text);
    if (*used + length >= size) {
        return false;
    }
    memcpy(out + *used, text, length + 1);
    *used += length;
    return true;
}

bool aka_scrobble_signature(aka_scrobble_param_t *params, size_t count, const char *secret,
                            char *scratch, size_t size, char hex[AKA_SCROBBLE_MD5_HEX_BYTES])
{
    qsort(params, count, sizeof(*params), by_name);
    size_t used = 0;
    bool fits = size > 0;
    for (size_t i = 0; fits && i < count; i++) {
        fits = add(scratch, size, &used, params[i].name)
               && add(scratch, size, &used, params[i].value);
    }
    if (!fits || !add(scratch, size, &used, secret)) {
        return false;
    }
    aka_scrobble_md5_hex(scratch, used, hex);
    return true;
}

// ---------------- ListenBrainz ----------------

static bool add_json_field(char *out, size_t size, size_t *used, const char *name,
                           const char *value)
{
    return add(out, size, used, name) && aka_scrobble_json_string(out, size, used, value);
}

static bool add_listen(char *out, size_t size, size_t *used, const aka_scrobble_entry_t *entry,
                       bool now_playing)
{
    char number[48];
    bool fits = add(out, size, used, "{");
    if (fits && !now_playing) {
        snprintf(number, sizeof(number), "\"listened_at\":%" PRId64 ",", entry->start);
        fits = add(out, size, used, number);
    }
    fits = fits && add(out, size, used, "\"track_metadata\":{")
           && add_json_field(out, size, used, "\"artist_name\":", entry->artist)
           && add_json_field(out, size, used, ",\"track_name\":", entry->title);
    if (fits && entry->album[0] != '\0') {
        fits = add_json_field(out, size, used, ",\"release_name\":", entry->album);
    }
    fits = fits && add(out, size, used,
                       ",\"additional_info\":{\"submission_client\":\"" CLIENT "\"");
    if (fits && entry->duration_s > 0) {
        snprintf(number, sizeof(number), ",\"duration\":%" PRIu32, entry->duration_s);
        fits = add(out, size, used, number);
    }
    return fits && add(out, size, used, "}}}");
}

size_t aka_scrobble_body_lb(const aka_scrobble_entry_t *entries, size_t count, bool now_playing,
                            char *body, size_t size)
{
    size_t used = 0;
    const char *type = now_playing ? "playing_now" : count == 1 ? "single" : "import";
    bool fits = add(body, size, &used, "{\"listen_type\":\"") && add(body, size, &used, type)
                && add(body, size, &used, "\",\"payload\":[");
    for (size_t i = 0; fits && i < count; i++) {
        fits = (i == 0 || add(body, size, &used, ","))
               && add_listen(body, size, &used, &entries[i], now_playing);
    }
    return fits && add(body, size, &used, "]}") ? used : 0;
}

// ---------------- Last.fm ----------------

typedef struct {
    char name[NAME_BYTES];
    char value[NUMBER_BYTES]; // of a number
} field_t;

typedef struct {
    aka_scrobble_param_t *params;
    field_t *fields;
    size_t count;
} form_t;

// `index` < 0: the name stands alone. `value` NULL: `number` is the value.
static void put(form_t *form, const char *name, int index, const char *value, int64_t number)
{
    field_t *field = &form->fields[form->count];
    if (index < 0) {
        snprintf(field->name, sizeof(field->name), "%s", name);
    } else {
        snprintf(field->name, sizeof(field->name), "%s[%d]", name, index);
    }
    if (value == NULL) {
        snprintf(field->value, sizeof(field->value), "%" PRId64, number);
        value = field->value;
    }
    form->params[form->count] = (aka_scrobble_param_t){.name = field->name, .value = value};
    form->count++;
}

static void collect(form_t *form, const aka_scrobble_config_t *config,
                    const aka_scrobble_entry_t *entries, size_t count, bool now_playing)
{
    put(form, "method", -1, now_playing ? "track.updateNowPlaying" : "track.scrobble", 0);
    put(form, "api_key", -1, config->lastfm_key, 0);
    put(form, "sk", -1, config->lastfm_session, 0);
    for (size_t i = 0; i < count; i++) {
        const aka_scrobble_entry_t *entry = &entries[i];
        const int index = now_playing ? -1 : (int)i;
        put(form, "artist", index, entry->artist, 0);
        put(form, "track", index, entry->title, 0);
        if (!now_playing) {
            put(form, "timestamp", index, NULL, entry->start);
        }
        if (entry->album[0] != '\0') {
            put(form, "album", index, entry->album, 0);
        }
        if (entry->duration_s > 0) {
            put(form, "duration", index, NULL, (int64_t)entry->duration_s);
        }
    }
}

static bool add_encoded(char *out, size_t size, size_t *used, const char *text)
{
    static const char plain[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    for (const char *c = text; *c != '\0'; c++) {
        char piece[4] = {*c};
        if (strchr(plain, *c) == NULL) {
            snprintf(piece, sizeof(piece), "%%%02X", (unsigned)(unsigned char)*c);
        }
        if (!add(out, size, used, piece)) {
            return false;
        }
    }
    return true;
}

static size_t encode_form(const form_t *form, const char *signature, char *body, size_t size)
{
    size_t used = 0;
    bool fits = size > 0;
    for (size_t i = 0; fits && i < form->count; i++) {
        fits = add_encoded(body, size, &used, form->params[i].name)
               && add(body, size, &used, "=")
               && add_encoded(body, size, &used, form->params[i].value)
               && add(body, size, &used, "&");
    }
    // `format` is not part of the signature.
    fits = fits && add(body, size, &used, "api_sig=") && add(body, size, &used, signature)
           && add(body, size, &used, "&format=json");
    return fits ? used : 0;
}

size_t aka_scrobble_body_lastfm(const aka_scrobble_config_t *config,
                                const aka_scrobble_entry_t *entries, size_t count,
                                bool now_playing, char *body, char *scratch, size_t size)
{
    const size_t max = COMMON_PARAMS + ENTRY_PARAMS * count;
    // PSRAM: over 10 KB for a full batch.
    form_t form = {
        .params = aka_scrobble_port_alloc(max * sizeof(*form.params)),
        .fields = aka_scrobble_port_alloc(max * sizeof(*form.fields)),
    };
    size_t length = 0;
    if (form.params != NULL && form.fields != NULL) {
        collect(&form, config, entries, count, now_playing);
        char hex[AKA_SCROBBLE_MD5_HEX_BYTES];
        if (aka_scrobble_signature(form.params, form.count, config->lastfm_secret, scratch, size,
                                   hex)) {
            length = encode_form(&form, hex, body, size);
        }
    }
    aka_scrobble_port_free(form.params);
    aka_scrobble_port_free(form.fields);
    return length;
}

// ---------------- answers ----------------

// The number after "name": in `answer`, or -1.
static long number_of(const char *answer, const char *name)
{
    const char *at = strstr(answer, name);
    if (at == NULL) {
        return -1;
    }
    at += strlen(name);
    while (*at == ' ' || *at == ':' || *at == '"') {
        at++;
    }
    return *at >= '0' && *at <= '9' ? strtol(at, NULL, 10) : -1;
}

// Last.fm's error numbers (https://www.last.fm/api/errorcodes).
static aka_scrobble_result_t lastfm_error(long code)
{
    switch (code) {
    case 4:  // authentication failed
    case 9:  // invalid session key
    case 10: // invalid API key
    case 13: // invalid signature
    case 14: // unauthorised token
    case 26: // suspended API key
        return AKA_SCROBBLE_AUTH;
    case 6: // invalid parameters
    case 7: // invalid resource
        return AKA_SCROBBLE_REJECTED;
    default: // offline, temporary, rate limit (29), and what is not known
        return AKA_SCROBBLE_RETRY;
    }
}

static aka_scrobble_result_t by_status(int status)
{
    if (status >= 200 && status < 300) {
        return AKA_SCROBBLE_OK;
    }
    if (status == 401 || status == 403) {
        return AKA_SCROBBLE_AUTH;
    }
    // Not found and timed out say nothing about the entries.
    if (status >= 400 && status < 500 && status != 404 && status != 408 && status != 429) {
        return AKA_SCROBBLE_REJECTED;
    }
    return AKA_SCROBBLE_RETRY;
}

aka_scrobble_result_t aka_scrobble_classify(unsigned service, int status, const char *answer,
                                            unsigned *ignored)
{
    if (ignored != NULL) {
        *ignored = 0;
    }
    if (status <= 0) {
        return AKA_SCROBBLE_RETRY;
    }
    if (service == AKA_SCROBBLE_LASTFM) {
        const long code = number_of(answer, "\"error\"");
        if (code >= 0) {
            return lastfm_error(code);
        }
        const long not_shown = number_of(answer, "\"ignored\"");
        if (ignored != NULL && not_shown > 0) {
            *ignored = (unsigned)not_shown;
        }
    }
    return by_status(status);
}
