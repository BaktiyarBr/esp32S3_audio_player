// The GET of aka_dlna_source.h on the board, through ESP-IDF's HTTP client.
// Its calls run in the player task (while it reads a source) and in the task
// that opens one.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_source.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"

#define TIMEOUT_MS 3000 // the player's watchdog gives a read 10 s
#define BUFFER_BYTES 2048
#define REDIRECTS_MAX 5

struct aka_dlna_get {
    esp_http_client_handle_t client;
    aka_dlna_answer_t *answer; // while the head is read
    int64_t range_start;
    int64_t range_total;
    bool ranges;
};

void *aka_dlna_get_alloc(size_t bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void aka_dlna_get_release(void *memory)
{
    heap_caps_free(memory);
}

// "bytes 100-199/1000"
static void content_range(aka_dlna_get_t *get, const char *value)
{
    if (strncasecmp(value, "bytes ", 6) != 0) {
        return;
    }
    char *end = NULL;
    const long long start = strtoll(value + 6, &end, 10);
    const char *slash = end != value + 6 ? strchr(end, '/') : NULL;
    if (slash == NULL || start < 0) {
        return;
    }
    get->range_start = start;
    const long long total = strtoll(slash + 1, &end, 10);
    get->range_total = end != slash + 1 && total > 0 ? total : -1;
}

static esp_err_t on_event(esp_http_client_event_t *event)
{
    aka_dlna_get_t *get = event->user_data;
    if (event->event_id != HTTP_EVENT_ON_HEADER || get->answer == NULL) {
        return ESP_OK;
    }
    if (strcasecmp(event->header_key, "content-type") == 0) {
        snprintf(get->answer->type, sizeof(get->answer->type), "%s", event->header_value);
    } else if (strcasecmp(event->header_key, "content-range") == 0) {
        content_range(get, event->header_value);
    } else if (strcasecmp(event->header_key, "accept-ranges") == 0) {
        get->ranges = strcasecmp(event->header_value, "bytes") == 0;
    }
    return ESP_OK;
}

// The client would print an address that it cannot read: none such is given.
static bool plain_url(const char *url)
{
    const char *authority = strstr(url, "://");
    if (authority == NULL) {
        return false;
    }
    authority += 3;
    const size_t len = strcspn(authority, "/?#");
    return len > 0
           && strspn(authority, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                "0123456789.-_:")
                  >= len;
}

static bool is_redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

// Sends the request and reads the head, along the redirects. The status, or 0.
static int ask(aka_dlna_get_t *get, int64_t *length)
{
    for (int hop = 0; hop <= REDIRECTS_MAX; hop++) {
        get->range_start = -1;
        get->range_total = -1;
        get->ranges = false;
        if (esp_http_client_open(get->client, 0) != ESP_OK) {
            return 0;
        }
        const int64_t said = esp_http_client_fetch_headers(get->client);
        if (said < 0) {
            return 0;
        }
        *length = esp_http_client_is_chunked_response(get->client) || said == 0 ? -1 : said;
        const int status = esp_http_client_get_status_code(get->client);
        if (!is_redirect(status)) {
            return status;
        }
        if (esp_http_client_set_redirection(get->client) != ESP_OK) {
            return status;
        }
        (void)esp_http_client_close(get->client);
    }
    return 0;
}

aka_dlna_get_t *aka_dlna_get_open(const char *url, uint64_t from, aka_dlna_answer_t *answer)
{
    *answer = (aka_dlna_answer_t){.total = -1};
    aka_dlna_get_t *get = aka_dlna_get_alloc(sizeof(*get));
    if (get == NULL || !plain_url(url)) {
        aka_dlna_get_release(get);
        return NULL;
    }
    memset(get, 0, sizeof(*get));
    const esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = TIMEOUT_MS,
        .buffer_size = BUFFER_BYTES,
        .buffer_size_tx = BUFFER_BYTES,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .user_agent = "aka_walkman",
        .event_handler = on_event,
        .user_data = get,
    };
    get->client = esp_http_client_init(&config);
    char range[40];
    snprintf(range, sizeof(range), "bytes=%" PRIu64 "-", from);
    if (get->client == NULL
        || esp_http_client_set_header(get->client, "Range", range) != ESP_OK) {
        aka_dlna_get_close(get);
        return NULL;
    }
    get->answer = answer;
    int64_t length = -1;
    answer->status = ask(get, &length);
    get->answer = NULL;
    const bool part = answer->status == 206 && get->range_start == (int64_t)from;
    if (!part && !(answer->status == 200 && from == 0)) {
        aka_dlna_get_close(get);
        return NULL;
    }
    answer->total = part ? get->range_total : length;
    answer->ranges = part || get->ranges;
    return get;
}

int aka_dlna_get_read(aka_dlna_get_t *get, void *buffer, size_t len)
{
    const int got = esp_http_client_read(get->client, buffer, (int)len);
    return got >= 0 ? got : -1;
}

void aka_dlna_get_close(aka_dlna_get_t *get)
{
    if (get == NULL) {
        return;
    }
    if (get->client != NULL) {
        (void)esp_http_client_cleanup(get->client);
    }
    aka_dlna_get_release(get);
}
