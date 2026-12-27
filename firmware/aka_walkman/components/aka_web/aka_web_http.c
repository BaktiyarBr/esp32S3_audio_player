#include "aka_web_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_mode.h"
#include "aka_player.h"
#include "aka_sd.h"
#include "aka_settings.h"
#include "aka_web_access.h"
#include "aka_web_json.h"
#include "aka_web_net.h"
#include "aka_web_server.h"
#include "esp_log.h"
#include "esp_timer.h"

#define TAG AKA_WEB_TAG
#define HOST_BYTES 64
#define ORIGIN_BYTES 80
#define SITE_BYTES 16
#define AUTH_BYTES 192
#define DRAIN_MAX_BYTES (64 * 1024)
// Silences of the sender, each recv_wait_timeout long, before it is given up.
#define SILENCES_MAX 4
#define LINGER_US (3 * 1000000LL)
#define ERROR_BYTES 160
#define US_PER_MS 1000
#define LENGTH_BYTES 24

static aka_web_guard_t guard;

// Of the request being answered; the server has one task.
static struct {
    size_t taken;         // of the body
    bool awaits_continue; // the sender holds the body back until told
} current;

bool aka_web_header(httpd_req_t *req, const char *name, char *out, size_t size)
{
    const esp_err_t err = httpd_req_get_hdr_value_str(req, name, out, size);
    if (err == ESP_OK) {
        return true;
    }
    if (err == ESP_ERR_NOT_FOUND) {
        out[0] = '\0';
        return false;
    }
    snprintf(out, size, "?");
    return true;
}

// Read at the start: the headers are gone once the answer is sent.
void aka_web_begin(httpd_req_t *req)
{
    char expect[SITE_BYTES];
    current.taken = 0;
    current.awaits_continue = aka_web_header(req, "Expect", expect, sizeof(expect))
                              && strcasecmp(expect, "100-continue") == 0;
}

static size_t body_left(const httpd_req_t *req)
{
    return req->content_len > current.taken ? req->content_len - current.taken : 0;
}

void aka_web_headers(httpd_req_t *req)
{
    static const struct {
        const char *name;
        const char *value;
    } HEADERS[] = {
        {"Cache-Control", "no-store"},
        {"X-Content-Type-Options", "nosniff"},
        {"X-Frame-Options", "DENY"},
        {"Content-Security-Policy", "default-src 'self'; frame-ancestors 'none'; base-uri 'none'"},
    };
    for (size_t i = 0; i < sizeof(HEADERS) / sizeof(HEADERS[0]); i++) {
        if (httpd_resp_set_hdr(req, HEADERS[i].name, HEADERS[i].value) != ESP_OK) {
            ESP_LOGW(TAG, "header not set");
        }
    }
}

esp_err_t aka_web_reply(httpd_req_t *req, const char *status, const char *type, const char *body)
{
    aka_web_headers(req);
    esp_err_t err = httpd_resp_set_status(req, status);
    if (err == ESP_OK && type != NULL) {
        err = httpd_resp_set_type(req, type);
    }
    if (err == ESP_OK) {
        err = httpd_resp_send(req, body, body != NULL ? HTTPD_RESP_USE_STRLEN : 0);
    }
    return err;
}

static bool read_away(httpd_req_t *req)
{
    char waste[128];
    if (body_left(req) > DRAIN_MAX_BYTES) {
        return false;
    }
    while (body_left(req) > 0) {
        const size_t left = body_left(req);
        if (aka_web_recv(req, waste, left < sizeof(waste) ? left : sizeof(waste)) <= 0) {
            return false;
        }
    }
    return true;
}

bool aka_web_discard(httpd_req_t *req)
{
    if (body_left(req) > 0 && body_left(req) <= DRAIN_MAX_BYTES) {
        aka_web_continue(req);
    }
    return read_away(req);
}

bool aka_web_drain(httpd_req_t *req)
{
    // A sender that waits for "100 Continue" has sent nothing to read away.
    return body_left(req) == 0 || (!current.awaits_continue && read_away(req));
}

// Closing with unread bytes resets the connection, which can lose an answer
// that the sender has not read yet. So what still comes is taken for a moment.
static void linger(httpd_req_t *req)
{
    if (current.awaits_continue) {
        return; // nothing is on its way
    }
    char waste[512];
    const int64_t end = esp_timer_get_time() + LINGER_US;
    while (esp_timer_get_time() < end && !aka_web_server_stopping()) {
        const int got = httpd_req_recv(req, waste, sizeof(waste));
        if (got <= 0 && got != HTTPD_SOCK_ERR_TIMEOUT) {
            break;
        }
    }
}

// An answer to a request whose body may still be on its way.
static esp_err_t turn_down(httpd_req_t *req, const char *status, const char *text)
{
    char body[ERROR_BYTES];
    snprintf(body, sizeof(body), "{\"error\":\"%s\"}", text);
    const bool drained = aka_web_drain(req);
    if (!drained && httpd_resp_set_hdr(req, "Connection", "close") != ESP_OK) {
        ESP_LOGW(TAG, "header not set");
    }
    const esp_err_t err = aka_web_reply(req, status, AKA_WEB_JSON_TYPE, body);
    if (!drained && err == ESP_OK) {
        linger(req);
    }
    return drained ? err : ESP_FAIL;
}

esp_err_t aka_web_error(httpd_req_t *req, const char *status, const char *text)
{
    return turn_down(req, status, text);
}

esp_err_t aka_web_fs_error(httpd_req_t *req, aka_web_fs_t why)
{
    static const struct {
        const char *status;
        const char *text;
    } ANSWERS[] = {
        [AKA_WEB_FS_OK] = {"200 OK", ""},
        [AKA_WEB_FS_NOT_FOUND] = {"404 Not Found", "not found"},
        [AKA_WEB_FS_EXISTS] = {"409 Conflict", "already exists"},
        [AKA_WEB_FS_NO_PARENT] = {"409 Conflict", "no such folder"},
        [AKA_WEB_FS_NOT_ALLOWED] = {"403 Forbidden", "not allowed"},
        [AKA_WEB_FS_FULL] = {"507 Insufficient Storage", "card full"},
        [AKA_WEB_FS_TOO_DEEP] = {"400 Bad Request", "path too long or too deep"},
        [AKA_WEB_FS_ERROR] = {"500 Internal Server Error", "card error"},
    };
    if (why != AKA_WEB_FS_OK && !aka_sd_is_mounted()) {
        return turn_down(req, "503 Service Unavailable", "no card");
    }
    return turn_down(req, ANSWERS[why].status, ANSWERS[why].text);
}

static esp_err_t refuse(httpd_req_t *req, aka_web_access_t why)
{
    switch (why) {
    case AKA_WEB_ASK_PASSWORD:
        if (httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"walkman\"") != ESP_OK) {
            ESP_LOGW(TAG, "header not set");
        }
        return turn_down(req, "401 Unauthorized", "password needed");
    case AKA_WEB_PAUSED:
        return turn_down(req, "429 Too Many Requests", "too many wrong passwords, wait");
    case AKA_WEB_NO_PASSWORD:
        return turn_down(req, "403 Forbidden",
                         "read only: set a web password on the player first");
    case AKA_WEB_CROSS_SITE:
        return turn_down(req, "403 Forbidden", "sent by another web page");
    default:
        return turn_down(req, "403 Forbidden", "unknown host name");
    }
}

bool aka_web_admit(httpd_req_t *req, bool write, esp_err_t *result)
{
    static char host[HOST_BYTES];
    static char origin[ORIGIN_BYTES];
    static char site[SITE_BYTES];
    static char authorization[AUTH_BYTES];
    static char password[AKA_WEB_PASSWORD_MAX + 1];
    static aka_web_net_t net;
    const bool has_host = aka_web_header(req, "Host", host, sizeof(host));
    const bool has_origin = aka_web_header(req, "Origin", origin, sizeof(origin));
    const bool has_site = aka_web_header(req, "Sec-Fetch-Site", site, sizeof(site));
    const bool has_auth =
        aka_web_header(req, "Authorization", authorization, sizeof(authorization));
    aka_web_net_read(&net);
    const char *const addresses[] = {net.station, net.access_point};
    // Unreadable: nothing may be changed, rather than anything.
    const bool known =
        aka_settings_get_str("web_password", password, sizeof(password)) == ESP_OK;
    const aka_web_request_t request = {
        .host = has_host ? host : NULL,
        .origin = has_origin ? origin : NULL,
        .fetch_site = has_site ? site : NULL,
        .authorization = has_auth ? authorization : NULL,
        .write = write,
        .from_setup_ap = known && strcmp(aka_mode_current(), "setup") == 0
                         && aka_web_net_from_access_point(httpd_req_to_sockfd(req)),
        .password = known ? password : "",
        .addresses = addresses,
        .address_count = 2,
    };
    const aka_web_access_t access =
        aka_web_access(&request, &guard, (uint32_t)(esp_timer_get_time() / US_PER_MS));
    memset(password, 0, sizeof(password));
    memset(authorization, 0, sizeof(authorization));
    if (access == AKA_WEB_ALLOW) {
        return true;
    }
    *result = refuse(req, access);
    return false;
}

void aka_web_continue(httpd_req_t *req)
{
    static const char GO_ON[] = "HTTP/1.1 100 Continue\r\n\r\n";
    if (!current.awaits_continue) {
        return;
    }
    current.awaits_continue = false;
    if (!aka_web_send_raw(req, GO_ON, strlen(GO_ON))) {
        ESP_LOGW(TAG, "continue not sent");
    }
}

int aka_web_recv(httpd_req_t *req, char *buffer, size_t len)
{
    for (int silences = 0; silences < SILENCES_MAX && !aka_web_server_stopping();) {
        const int got = httpd_req_recv(req, buffer, len);
        if (got != HTTPD_SOCK_ERR_TIMEOUT) {
            current.taken += got > 0 ? (size_t)got : 0;
            return got > 0 ? got : -1;
        }
        silences++;
    }
    return -1;
}

bool aka_web_body(httpd_req_t *req, char *buffer, size_t size)
{
    if (req->content_len >= size) {
        return false;
    }
    aka_web_continue(req);
    size_t have = 0;
    while (have < req->content_len) {
        const int got = aka_web_recv(req, buffer + have, req->content_len - have);
        if (got <= 0) {
            return false;
        }
        have += (size_t)got;
    }
    buffer[have] = '\0';
    return true;
}

bool aka_web_length(httpd_req_t *req, uint32_t *bytes)
{
    char text[LENGTH_BYTES];
    if (aka_web_header(req, "Transfer-Encoding", text, sizeof(text))) {
        return false;
    }
    *bytes = 0;
    if (!aka_web_header(req, "Content-Length", text, sizeof(text))) {
        return true;
    }
    // The server keeps the length in 32 bits and would silently cut a longer one.
    const unsigned long long said = strtoull(text, NULL, 10);
    if (text[0] == '?' || said >= UINT32_MAX) {
        return false;
    }
    *bytes = (uint32_t)said;
    return true;
}

bool aka_web_send_raw(httpd_req_t *req, const char *data, size_t len)
{
    while (len > 0) {
        const int sent = httpd_send(req, data, len);
        if (sent <= 0 || aka_web_server_stopping()) {
            return false;
        }
        data += sent;
        len -= (size_t)sent;
    }
    return true;
}

bool aka_web_card(httpd_req_t *req, esp_err_t *result)
{
    if (aka_sd_is_mounted()) {
        return true;
    }
    *result = turn_down(req, "503 Service Unavailable", "no card");
    return false;
}

static bool made(httpd_req_t *req, aka_web_path_t got, esp_err_t *result)
{
    if (got == AKA_WEB_PATH_OK) {
        return true;
    }
    *result = got == AKA_WEB_PATH_FORBIDDEN
                  ? turn_down(req, "403 Forbidden", "not allowed")
                  : turn_down(req, "400 Bad Request", "bad file name");
    return false;
}

bool aka_web_spelled(httpd_req_t *req, const char *path, esp_err_t *result)
{
    if (aka_web_store_spelled(AKA_WEB_ROOT, path, aka_web_store_exists)) {
        return true;
    }
    *result = turn_down(req, "404 Not Found", "no such name");
    return false;
}

bool aka_web_uri_path(httpd_req_t *req, size_t prefix, char path[AKA_WEB_PATH_MAX],
                      esp_err_t *result)
{
    static char decoded[AKA_WEB_PATH_MAX];
    const char *rest = req->uri + prefix;
    const bool sound =
        aka_web_url_decode(rest, strcspn(rest, "?#"), decoded, sizeof(decoded));
    return made(req,
                sound ? aka_web_path_make(decoded, path, AKA_WEB_PATH_MAX) : AKA_WEB_PATH_BAD,
                result)
           && aka_web_card(req, result) && aka_web_spelled(req, path, result);
}

bool aka_web_json_path(httpd_req_t *req, const char *rel, char path[AKA_WEB_PATH_MAX],
                       esp_err_t *result)
{
    return made(req, aka_web_path_make(rel, path, AKA_WEB_PATH_MAX), result)
           && aka_web_card(req, result) && aka_web_spelled(req, path, result);
}

bool aka_web_playing(const char *path)
{
    static char now[AKA_WEB_PATH_MAX];
    return aka_player_current_path(now, sizeof(now)) == ESP_OK
           && aka_web_path_within(now, path);
}
