// The JSON API of the Dashboard, Settings and EQ pages.
//   GET  /api/status
//   GET  /api/settings          every value, secrets as "***"
//   GET  /api/settings/info     types and ranges
//   POST /api/settings          {"key":value,...}
//   GET  /api/eq
//   POST /api/eq                {"enabled":..} {"preset":n} {"band":i,"gain_db":..}
//   POST /api/auth              nothing; whether the password is right
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_dsp.h"
#include "aka_mode.h"
#include "aka_power.h"
#include "aka_session.h"
#include "aka_settings.h"
#include "aka_web_access.h"
#include "aka_web_handlers.h"
#include "aka_web_http.h"
#include "aka_web_json.h"
#include "aka_web_net.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"

#define TAG AKA_WEB_TAG
#define BODY_BYTES 4096
#define ESCAPED_BYTES (6 * AKA_SETTING_TEXT_MAX)
#define PIECE_BYTES (ESCAPED_BYTES + 128)
#define TEXT_ESCAPED_BYTES (6 * AKA_SESSION_TEXT_MAX)
#define MEMBERS_MAX 64 // of one POST
#define MASK "***"
#define PASSWORD_KEY "web_password"
#define US_PER_S 1000000

static char body[BODY_BYTES]; // the server has one task
static char piece[PIECE_BYTES];
static char escaped[ESCAPED_BYTES];
static char value_text[AKA_SETTING_TEXT_MAX];
static aka_web_json_member_t member;

static esp_err_t begin(httpd_req_t *req, const char *first)
{
    aka_web_headers(req);
    const esp_err_t err = httpd_resp_set_type(req, AKA_WEB_JSON_TYPE);
    return err == ESP_OK ? httpd_resp_sendstr_chunk(req, first) : err;
}

static esp_err_t finish(httpd_req_t *req, esp_err_t err, const char *last)
{
    err = err == ESP_OK ? httpd_resp_sendstr_chunk(req, last) : err;
    return err == ESP_OK ? httpd_resp_sendstr_chunk(req, NULL) : err;
}

static esp_err_t ok(httpd_req_t *req)
{
    return aka_web_reply(req, "200 OK", AKA_WEB_JSON_TYPE, "{\"ok\":true}");
}

// ---------------- status ----------------

// What the pages may do with this player from where they are.
static const char *access_name(httpd_req_t *req)
{
    static char password[AKA_WEB_PASSWORD_MAX + 1];
    if (aka_settings_get_str(PASSWORD_KEY, password, sizeof(password)) != ESP_OK) {
        return "readonly";
    }
    const bool set = password[0] != '\0';
    memset(password, 0, sizeof(password));
    if (set) {
        return "password";
    }
    return strcmp(aka_mode_current(), "setup") == 0
                   && aka_web_net_from_access_point(httpd_req_to_sockfd(req))
               ? "open"
               : "readonly";
}

static esp_err_t send_playing(httpd_req_t *req)
{
    static aka_session_info_t info;
    static char title[TEXT_ESCAPED_BYTES];
    static char artist[TEXT_ESCAPED_BYTES];
    static char album[TEXT_ESCAPED_BYTES];
    static char format[6 * AKA_SESSION_FORMAT_MAX];
    static const char *const STATES[] = {"stopped", "playing", "paused"};
    if (aka_session_info(&info) != ESP_OK) {
        info = (aka_session_info_t){0};
    }
    (void)aka_web_json_escape(info.title, title, sizeof(title));
    (void)aka_web_json_escape(info.artist, artist, sizeof(artist));
    (void)aka_web_json_escape(info.album, album, sizeof(album));
    (void)aka_web_json_escape(info.format, format, sizeof(format));
    snprintf(piece, sizeof(piece),
             "\"playing\":{\"state\":\"%s\",\"title\":\"%s\",\"artist\":\"%s\","
             "\"album\":\"%s\",\"format\":\"%s\",\"position_ms\":%" PRIu32
             ",\"duration_ms\":%" PRIu32 "},",
             STATES[info.state <= AKA_SESSION_PAUSED ? info.state : 0], title, artist, album,
             format, info.position_ms, info.duration_ms);
    return httpd_resp_sendstr_chunk(req, piece);
}

static esp_err_t send_battery(httpd_req_t *req)
{
    static const char *const CHARGE[] = {"unknown", "discharging", "charging", "full"};
    const aka_power_status_t power = aka_power_status();
    snprintf(piece, sizeof(piece),
             "\"battery\":{\"percent\":%d,\"millivolts\":%u,\"state\":\"%s\"},",
             (int)power.soc_percent, (unsigned)power.millivolts,
             CHARGE[power.state <= AKA_CHARGE_FULL ? power.state : 0]);
    return httpd_resp_sendstr_chunk(req, piece);
}

static esp_err_t send_system(httpd_req_t *req)
{
    uint64_t total = 0;
    uint64_t unused = 0;
    char card[96] = "null";
    if (esp_vfs_fat_info(AKA_WEB_ROOT, &total, &unused) == ESP_OK) {
        snprintf(card, sizeof(card), "{\"total\":%" PRIu64 ",\"free\":%" PRIu64 "}", total, unused);
    }
    (void)aka_web_json_escape(esp_app_get_description()->version, escaped, sizeof(escaped));
    snprintf(piece, sizeof(piece),
             "\"system\":{\"version\":\"%.190s\",\"uptime_s\":%lld,\"heap_internal\":%u,"
             "\"heap_psram\":%u,\"card\":%s},\"access\":\"%s\"}",
             escaped, (long long)(esp_timer_get_time() / US_PER_S),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), card, access_name(req));
    return httpd_resp_sendstr_chunk(req, piece);
}

static esp_err_t status(httpd_req_t *req)
{
    esp_err_t err = begin(req, "{");
    err = err == ESP_OK ? send_playing(req) : err;
    err = err == ESP_OK ? send_battery(req) : err;
    err = err == ESP_OK ? send_system(req) : err;
    return err == ESP_OK ? httpd_resp_sendstr_chunk(req, NULL) : err;
}

// ---------------- settings ----------------

// "key":value into `piece`; false for one that cannot be read.
static bool format_setting(const aka_setting_t *setting, bool first)
{
    const bool secret = (setting->flags & AKA_SETTING_SECRET) != 0;
    const char *comma = first ? "" : ",";
    if (!secret && setting->type != AKA_SETTING_STRING) {
        int32_t number = 0;
        if (aka_settings_get_int(setting->key, &number) != ESP_OK) {
            return false;
        }
        snprintf(piece, sizeof(piece), "%s\"%s\":%" PRId32, comma, setting->key, number);
        return true;
    }
    // Never the value of a secret: aka_settings_show() hides it.
    if (aka_settings_show(setting->key, value_text, sizeof(value_text)) != ESP_OK
        || !aka_web_json_escape(value_text, escaped, sizeof(escaped))) {
        return false;
    }
    snprintf(piece, sizeof(piece), "%s\"%s\":\"%s\"", comma, setting->key, escaped);
    return true;
}

static bool format_info(const aka_setting_t *setting, bool first)
{
    static const char *const TYPES[] = {"int", "bool", "string"};
    snprintf(piece, sizeof(piece),
             "%s{\"key\":\"%s\",\"type\":\"%s\",\"min\":%" PRId32 ",\"max\":%" PRId32
             ",\"secret\":%s}",
             first ? "" : ",", setting->key, TYPES[setting->type], setting->min, setting->max,
             (setting->flags & AKA_SETTING_SECRET) != 0 ? "true" : "false");
    return true;
}

static esp_err_t each_setting(httpd_req_t *req, const char *open, const char *close,
                              bool (*format)(const aka_setting_t *setting, bool first))
{
    esp_err_t err = begin(req, open);
    bool first = true;
    for (const char *key = aka_settings_next_key(NULL); key != NULL && err == ESP_OK;
         key = aka_settings_next_key(key)) {
        const aka_setting_t *setting = aka_settings_find(key);
        if (setting != NULL && format(setting, first)) {
            err = httpd_resp_sendstr_chunk(req, piece);
            first = false;
        }
    }
    return finish(req, err, close);
}

static bool whole_number(const char *text, int32_t *out)
{
    char *end = NULL;
    const long long number = strtoll(text, &end, 10);
    if (end == text || *end != '\0' || number < INT32_MIN || number > INT32_MAX) {
        return false;
    }
    *out = (int32_t)number;
    return true;
}

// Whether this member of a POST is left alone: a secret sent back as it was
// shown.
static bool echoed(const aka_setting_t *setting)
{
    return (setting->flags & AKA_SETTING_SECRET) != 0 && strcmp(member.value, MASK) == 0;
}

// NULL if `member` can be set, else what is wrong with it.
static const char *unfit(const aka_setting_t *setting)
{
    if (setting == NULL) {
        return "unknown setting";
    }
    if (setting->type == AKA_SETTING_STRING) {
        const size_t length = strlen(member.value);
        if (member.type != AKA_WEB_JSON_STRING) {
            return "a text is expected";
        }
        if (length > (size_t)setting->max || length < (size_t)setting->min) {
            return "text too long or too short";
        }
        if (strcmp(setting->key, PASSWORD_KEY) == 0 && length > 0 && length < AKA_WEB_PASSWORD_MIN
            && !echoed(setting)) {
            return "a password has at least 8 characters";
        }
        return NULL;
    }
    int32_t number = 0;
    if (!whole_number(member.value, &number) || number < setting->min || number > setting->max) {
        return "number out of range";
    }
    return NULL;
}

// The first password comes from the player's display, never over the network.
static bool first_password(const aka_setting_t *setting)
{
    if (strcmp(setting->key, PASSWORD_KEY) != 0 || echoed(setting) || member.value[0] == '\0') {
        return false;
    }
    char current[AKA_WEB_PASSWORD_MAX + 1];
    const bool none = aka_settings_get_str(PASSWORD_KEY, current, sizeof(current)) != ESP_OK
                      || current[0] == '\0';
    memset(current, 0, sizeof(current));
    return none;
}

// One pass over the body: checks only, or sets. NULL if all went well.
static const char *each_member(bool set)
{
    aka_web_json_reader_t reader = {.at = body};
    int got = 0;
    for (int count = 0; (got = aka_web_json_next(&reader, &member)) == 1; count++) {
        const aka_setting_t *setting = aka_settings_find(member.key);
        const char *wrong = count < MEMBERS_MAX ? unfit(setting) : "too many settings";
        if (wrong != NULL) {
            return wrong;
        }
        if (first_password(setting)) {
            return "set the first password on the player";
        }
        if (!set || echoed(setting)) {
            continue;
        }
        int32_t number = 0;
        const esp_err_t err = setting->type == AKA_SETTING_STRING
                                  ? aka_settings_set_str(member.key, member.value)
                              : whole_number(member.value, &number)
                                  ? aka_settings_set_int(member.key, number)
                                  : ESP_ERR_INVALID_ARG;
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "set key=%s rc=%s", member.key, esp_err_to_name(err));
            return "not accepted";
        }
    }
    return got == 0 ? NULL : "not a flat JSON object";
}

static esp_err_t set_settings(httpd_req_t *req)
{
    if (!aka_web_body(req, body, sizeof(body))) {
        return aka_web_error(req, "400 Bad Request", "bad request");
    }
    // All are checked before the first one is set.
    const char *wrong = each_member(false);
    wrong = wrong != NULL ? wrong : each_member(true);
    memset(body, 0, sizeof(body)); // it may hold a password
    memset(&member, 0, sizeof(member));
    return wrong != NULL ? aka_web_error(req, "400 Bad Request", wrong) : ok(req);
}

// ---------------- equaliser ----------------

static esp_err_t send_eq(httpd_req_t *req)
{
    snprintf(piece, sizeof(piece), "{\"enabled\":%s,\"preset\":%d,\"presets\":[",
             aka_dsp_eq_enabled() ? "true" : "false", (int)aka_dsp_eq_preset());
    esp_err_t err = begin(req, piece);
    for (int i = 0; i < AKA_DSP_PRESET_COUNT && err == ESP_OK; i++) {
        snprintf(piece, sizeof(piece), "%s\"%s\"", i > 0 ? "," : "",
                 aka_dsp_preset_name((aka_dsp_preset_t)i));
        err = httpd_resp_sendstr_chunk(req, piece);
    }
    err = err == ESP_OK ? httpd_resp_sendstr_chunk(req, "],\"bands\":[") : err;
    for (size_t i = 0; i < AKA_DSP_BANDS && err == ESP_OK; i++) {
        aka_dsp_band_t band = {0};
        (void)aka_dsp_eq_band(i, &band);
        snprintf(piece, sizeof(piece), "%s{\"hz\":%.1f,\"gain_db\":%.2f,\"q\":%.2f}",
                 i > 0 ? "," : "", (double)band.hz, (double)band.gain_db, (double)band.q);
        err = httpd_resp_sendstr_chunk(req, piece);
    }
    return finish(req, err, "]}");
}

// The number `key` of the body; `*value` stays as it is if the body has none.
// false if it is there and is no number.
static bool float_of(const char *key, float *value)
{
    if (!aka_web_json_find(body, key, &member)) {
        return true;
    }
    char *end = NULL;
    const float number = strtof(member.value, &end);
    if (end == member.value || *end != '\0' || !isfinite(number)) {
        return false;
    }
    *value = number;
    return true;
}

static bool set_band(void)
{
    int32_t index = -1;
    if (!aka_web_json_find(body, "band", &member) || !whole_number(member.value, &index)
        || index < 0 || index >= AKA_DSP_BANDS) {
        return false;
    }
    aka_dsp_band_t band = {0};
    return aka_dsp_eq_band((size_t)index, &band) == ESP_OK && float_of("hz", &band.hz)
           && float_of("gain_db", &band.gain_db) && float_of("q", &band.q)
           && aka_dsp_set_eq_band((size_t)index, &band) == ESP_OK;
}

// The settings component sees what changes here and keeps it, as it does what
// is changed on the player.
static esp_err_t set_eq(httpd_req_t *req)
{
    if (!aka_web_body(req, body, sizeof(body))) {
        return aka_web_error(req, "400 Bad Request", "bad request");
    }
    int32_t number = 0;
    bool good = true;
    if (aka_web_json_find(body, "enabled", &member)) {
        aka_dsp_set_eq_enabled(strcmp(member.value, "0") != 0);
    }
    if (aka_web_json_find(body, "preset", &member)) {
        good = whole_number(member.value, &number) && number >= 0 && number < AKA_DSP_PRESET_COUNT
               && aka_dsp_set_eq_preset((aka_dsp_preset_t)number) == ESP_OK;
    }
    if (good && aka_web_json_find(body, "band", &member)) {
        good = set_band();
    }
    return good ? ok(req) : aka_web_error(req, "400 Bad Request", "bad value");
}

esp_err_t aka_web_api_handle(httpd_req_t *req)
{
    const size_t len = strcspn(req->uri, "?");
    const bool get = req->method == HTTP_GET;
    const bool post = req->method == HTTP_POST;
    if (get && len == 11 && strncmp(req->uri, "/api/status", len) == 0) {
        return status(req);
    }
    if (get && len == 13 && strncmp(req->uri, "/api/settings", len) == 0) {
        return each_setting(req, "{", "}", format_setting);
    }
    if (get && len == 18 && strncmp(req->uri, "/api/settings/info", len) == 0) {
        return each_setting(req, "[", "]", format_info);
    }
    if (post && len == 13 && strncmp(req->uri, "/api/settings", len) == 0) {
        return set_settings(req);
    }
    // Nothing to do: the pages send it to be asked for the password.
    if (post && len == 9 && strncmp(req->uri, "/api/auth", len) == 0) {
        return aka_web_discard(req) ? ok(req) : ESP_FAIL;
    }
    if (len == 7 && strncmp(req->uri, "/api/eq", len) == 0 && (get || post)) {
        return get ? send_eq(req) : set_eq(req);
    }
    return aka_web_error(req, "404 Not Found", "not found");
}
