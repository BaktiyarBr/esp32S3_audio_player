// TLS's buffers are in PSRAM (sdkconfig.defaults of aka_stream and others).
// Nothing is tried when little internal memory is left. Addresses of the audio
// files carry a key of their own and are never logged.
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "aka_sp_net.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

#define TAG "spotify"
#define TIMEOUT_MS 4000 // of one step on a connection
#define ANSWER_MS 8000  // of a whole answer
#define INTERNAL_MIN_BYTES (20 * 1024)
#define HOST_MAX 96
#define RECEIVE_BYTES 2048
#define SEND_BYTES 2048 // a request line with a long address or token
#define AUTH_BYTES 560
#define URL_MAX 2048
#define RANGE_BYTES 64

static atomic_bool quitting;
static int ap_socket = -1;

void aka_sp_net_quit(bool value)
{
    atomic_store(&quitting, value);
}

bool aka_sp_net_quitting(void)
{
    return atomic_load(&quitting);
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool may_start(void)
{
    if (atomic_load(&quitting)) {
        return false;
    }
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < INTERNAL_MIN_BYTES) {
        ESP_LOGW(TAG, "no memory for a connection");
        return false;
    }
    return true;
}

// ---------------- the access point ----------------

static bool wait_for(int fd, bool writing, uint32_t ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval wait = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    return select(fd + 1, writing ? NULL : &set, writing ? &set : NULL, NULL, &wait) > 0;
}

static bool ap_write(void *ctx, const void *data, size_t len)
{
    (void)ctx;
    const uint8_t *at = data;
    const uint32_t since = now_ms();
    while (len > 0) {
        // Not for quitting: the goodbye has to get out.
        if (ap_socket < 0 || now_ms() - since > TIMEOUT_MS) {
            return false;
        }
        const ssize_t sent = send(ap_socket, at, len, 0);
        if (sent < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            return false;
        }
        if (sent > 0) {
            at += sent;
            len -= (size_t)sent;
        } else {
            (void)wait_for(ap_socket, true, 100);
        }
    }
    return true;
}

static int ap_read(void *ctx, void *data, size_t len, uint32_t timeout_ms)
{
    (void)ctx;
    if (ap_socket < 0 || atomic_load(&quitting)) {
        return -1;
    }
    if (!wait_for(ap_socket, false, timeout_ms)) {
        return 0;
    }
    const ssize_t got = recv(ap_socket, data, len, 0);
    if (got > 0) {
        return (int)got;
    }
    return got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
}

// Connects without waiting longer than TIMEOUT_MS.
static int dial(const struct addrinfo *address)
{
    const int fd = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (fd < 0) {
        return -1;
    }
    const int flags = fcntl(fd, F_GETFL, 0);
    int error = 0;
    socklen_t size = sizeof(error);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0
        || (connect(fd, address->ai_addr, address->ai_addrlen) != 0 && errno != EINPROGRESS)
        || !wait_for(fd, true, TIMEOUT_MS)
        || getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

bool aka_sp_net_connect(const char *address, aka_sp_io_t *io)
{
    aka_sp_net_disconnect();
    const char *colon = strrchr(address, ':');
    char host[HOST_MAX];
    if (!may_start() || colon == NULL || (size_t)(colon - address) >= sizeof(host)) {
        return false;
    }
    memcpy(host, address, (size_t)(colon - address));
    host[colon - address] = '\0';
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *found = NULL;
    if (getaddrinfo(host, colon + 1, &hints, &found) != 0 || found == NULL) {
        return false;
    }
    ap_socket = dial(found);
    freeaddrinfo(found);
    if (ap_socket < 0) {
        return false;
    }
    *io = (aka_sp_io_t){.write = ap_write, .read = ap_read};
    return true;
}

void aka_sp_net_disconnect(void)
{
    if (ap_socket >= 0) {
        close(ap_socket);
        ap_socket = -1;
    }
}

// ---------------- HTTPS ----------------

static bool https_url(const char *url)
{
    return strncmp(url, "https://", 8) == 0 && strlen(url) < URL_MAX;
}

static esp_http_client_handle_t client_new(const char *url, esp_http_client_method_t method,
                                           http_event_handle_cb on_event, void *user)
{
    const esp_http_client_config_t config = {
        .url = url,
        .method = method,
        .timeout_ms = TIMEOUT_MS,
        .buffer_size = RECEIVE_BYTES,
        .buffer_size_tx = SEND_BYTES,
        .user_agent = "aka_walkman",
        .disable_auto_redirect = true,
        .keep_alive_enable = true,
        .event_handler = on_event,
        .user_data = user,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    return esp_http_client_init(&config);
}

// The whole body into `out`; false if it does not fit or takes too long.
static bool body(esp_http_client_handle_t client, uint8_t *out, size_t size, size_t *len)
{
    const uint32_t since = now_ms();
    *len = 0;
    while (!esp_http_client_is_complete_data_received(client)) {
        if (*len >= size || atomic_load(&quitting) || now_ms() - since > ANSWER_MS) {
            return false;
        }
        const int got = esp_http_client_read(client, (char *)out + *len, (int)(size - *len));
        if (got < 0) {
            return false;
        }
        if (got == 0 && !esp_http_client_is_complete_data_received(client)) {
            return false;
        }
        *len += (size_t)got;
    }
    return true;
}

static bool exchange(esp_http_client_handle_t client, const aka_sp_https_t *request,
                     int *status, uint8_t *out, size_t size, size_t *len)
{
    const size_t send = request->body != NULL ? strlen(request->body) : 0;
    if (request->post
        && esp_http_client_set_header(client, "Content-Type",
                                      "application/x-www-form-urlencoded")
               != ESP_OK) {
        return false;
    }
    if (request->bearer != NULL) {
        char value[AUTH_BYTES];
        const int n = snprintf(value, sizeof(value), "Bearer %s", request->bearer);
        const bool set = n > 0 && (size_t)n < sizeof(value)
                         && esp_http_client_set_header(client, "Authorization", value) == ESP_OK;
        memset(value, 0, sizeof(value));
        if (!set) {
            return false;
        }
    }
    if (esp_http_client_open(client, (int)send) != ESP_OK
        || (send > 0
            && esp_http_client_write(client, request->body, (int)send) != (int)send)
        || esp_http_client_fetch_headers(client) < 0) {
        return false;
    }
    *status = esp_http_client_get_status_code(client);
    return *status > 0 && body(client, out, size, len);
}

bool aka_sp_net_https(const aka_sp_https_t *request, int *status, uint8_t *out, size_t size,
                      size_t *len)
{
    *status = 0;
    *len = 0;
    if (!may_start() || !https_url(request->url)) {
        return false;
    }
    esp_http_client_handle_t client = client_new(
        request->url, request->post ? HTTP_METHOD_POST : HTTP_METHOD_GET, NULL, NULL);
    if (client == NULL) {
        return false;
    }
    const bool ok = exchange(client, request, status, out, size, len);
    (void)esp_http_client_cleanup(client);
    return ok;
}

// ---------------- ranged downloads ----------------

struct aka_sp_range {
    esp_http_client_handle_t client;
    bool ranged; // the answer named a range, from `from` of `total`
    uint64_t from;
    uint64_t total;
};

// "bytes 0-65535/4242424"
static esp_err_t on_header(esp_http_client_event_t *event)
{
    aka_sp_range_t *range = event->user_data;
    if (event->event_id != HTTP_EVENT_ON_HEADER
        || strcasecmp(event->header_key, "Content-Range") != 0
        || strncmp(event->header_value, "bytes ", 6) != 0) {
        return ESP_OK;
    }
    const char *from = event->header_value + 6;
    const char *slash = strchr(from, '/');
    if (slash != NULL && slash[1] >= '0' && slash[1] <= '9') {
        range->from = strtoull(from, NULL, 10);
        range->total = strtoull(slash + 1, NULL, 10);
        range->ranged = true;
    }
    return ESP_OK;
}

aka_sp_range_t *aka_sp_range_open(const char *url)
{
    if (!https_url(url)) {
        return NULL;
    }
    aka_sp_range_t *range = calloc(1, sizeof(*range));
    if (range == NULL) {
        return NULL;
    }
    range->client = client_new(url, HTTP_METHOD_GET, on_header, range);
    if (range->client == NULL) {
        free(range);
        return NULL;
    }
    return range;
}

static esp_err_t range_once(aka_sp_range_t *range, uint64_t offset, uint8_t *out, size_t len,
                            size_t *got, uint64_t *total)
{
    char wanted[RANGE_BYTES];
    snprintf(wanted, sizeof(wanted), "bytes=%llu-%llu", (unsigned long long)offset,
             (unsigned long long)(offset + len - 1));
    range->ranged = false;
    if (esp_http_client_set_header(range->client, "Range", wanted) != ESP_OK
        || esp_http_client_open(range->client, 0) != ESP_OK
        || esp_http_client_fetch_headers(range->client) < 0) {
        return ESP_FAIL;
    }
    const int status = esp_http_client_get_status_code(range->client);
    if (status != 206 || !range->ranged || range->from != offset) {
        ESP_LOGW(TAG, "audio download status=%d", status);
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (!body(range->client, out, len, got)) {
        return ESP_FAIL;
    }
    *total = range->total;
    return ESP_OK;
}

esp_err_t aka_sp_range_get(aka_sp_range_t *range, uint64_t offset, uint8_t *out, size_t len,
                           size_t *got, uint64_t *total)
{
    *got = 0;
    if (atomic_load(&quitting) || len == 0) {
        return ESP_FAIL;
    }
    esp_err_t err = range_once(range, offset, out, len, got, total);
    if (err != ESP_OK) {
        // The kept connection may be stale: the next try makes a new one.
        (void)esp_http_client_close(range->client);
    }
    return err;
}

void aka_sp_range_close(aka_sp_range_t *range)
{
    if (range != NULL) {
        (void)esp_http_client_cleanup(range->client);
        free(range);
    }
}
