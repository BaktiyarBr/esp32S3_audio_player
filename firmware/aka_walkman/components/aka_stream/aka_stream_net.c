// The network on the board: TCP and TLS through esp-tls, certificates checked
// against ESP-IDF's bundle.
#include <errno.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>

#include "aka_stream_core.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_tls.h"

#define TAG AKA_STREAM_TAG
#define CONNECT_TIMEOUT_MS 5000
#define READ_TIMEOUT_S 3 // of a record that stops half way
// Free internal RAM below which a connection is not tried: it would fail in a
// place that cannot say why, or take what the audio needs.
#define INTERNAL_MIN_BYTES (14 * 1024)
#define INTERNAL_MIN_TLS_BYTES (20 * 1024)

struct aka_net {
    esp_tls_t *tls;
    int socket;
    bool secure;
};

static bool enough_memory(bool tls)
{
    const size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (free_internal >= (tls ? INTERNAL_MIN_TLS_BYTES : INTERNAL_MIN_BYTES)) {
        return true;
    }
    ESP_LOGE(TAG, "no memory free_int=%u", (unsigned)free_internal);
    return false;
}

// Whether the failure came before any TLS: the name, the socket or the server.
static aka_stream_error_t why(esp_tls_t *tls, bool secure)
{
    esp_tls_error_handle_t handle = NULL;
    int code = 0;
    int flags = 0;
    esp_err_t last = ESP_FAIL;
    if (esp_tls_get_error_handle(tls, &handle) == ESP_OK && handle != NULL) {
        last = esp_tls_get_and_clear_last_error(handle, &code, &flags);
    }
    const bool before_tls = last == ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME
                            || last == ESP_ERR_ESP_TLS_CANNOT_CREATE_SOCKET
                            || last == ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST
                            || last == ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT;
    if (last == ESP_ERR_NO_MEM) {
        return AKA_STREAM_ERR_NO_MEMORY;
    }
    if (!secure || before_tls) {
        ESP_LOGW(TAG, "connect failed rc=%s", esp_err_to_name(last));
        return AKA_STREAM_ERR_CONNECT;
    }
    ESP_LOGW(TAG, "tls rc=%s code=-0x%x flags=0x%x", esp_err_to_name(last), (unsigned)-code,
             (unsigned)flags);
    return AKA_STREAM_ERR_TLS;
}

aka_stream_error_t aka_stream_net_open(const aka_url_t *url, aka_net_t **out)
{
    *out = NULL;
    if (!enough_memory(url->tls)) {
        return AKA_STREAM_ERR_NO_MEMORY;
    }
    aka_net_t *net = aka_stream_port_alloc(sizeof(*net));
    esp_tls_t *tls = esp_tls_init();
    if (net == NULL || tls == NULL) {
        aka_stream_port_free(net);
        if (tls != NULL) {
            esp_tls_conn_destroy(tls);
        }
        return AKA_STREAM_ERR_NO_MEMORY;
    }
    const esp_tls_cfg_t config = {
        .timeout_ms = CONNECT_TIMEOUT_MS,
        .crt_bundle_attach = url->tls ? esp_crt_bundle_attach : NULL,
        .is_plain_tcp = !url->tls,
    };
    if (esp_tls_conn_new_sync(url->host, (int)strlen(url->host), url->port, &config, tls) != 1) {
        const aka_stream_error_t error = why(tls, url->tls);
        esp_tls_conn_destroy(tls);
        aka_stream_port_free(net);
        return error;
    }
    *net = (aka_net_t){.tls = tls, .socket = -1, .secure = url->tls};
    const struct timeval patience = {.tv_sec = READ_TIMEOUT_S};
    if (esp_tls_get_conn_sockfd(tls, &net->socket) != ESP_OK
        || setsockopt(net->socket, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience)) != 0) {
        aka_stream_net_close(net);
        return AKA_STREAM_ERR_CONNECT;
    }
    *out = net;
    return AKA_STREAM_NO_ERROR;
}

bool aka_stream_net_write(aka_net_t *net, const void *data, size_t len)
{
    const uint8_t *at = data;
    while (len > 0) {
        const ssize_t sent = esp_tls_conn_write(net->tls, at, len);
        if (sent == ESP_TLS_ERR_SSL_WANT_READ || sent == ESP_TLS_ERR_SSL_WANT_WRITE) {
            aka_stream_port_sleep(10);
            continue;
        }
        if (sent <= 0) {
            return false;
        }
        at += sent;
        len -= (size_t)sent;
    }
    return true;
}

static bool readable(const aka_net_t *net, uint32_t timeout_ms)
{
    // TLS may hold decrypted bytes that the socket no longer shows.
    if (net->secure && esp_tls_get_bytes_avail(net->tls) > 0) {
        return true;
    }
    fd_set set;
    FD_ZERO(&set);
    FD_SET(net->socket, &set);
    struct timeval wait = {.tv_sec = timeout_ms / 1000,
                           .tv_usec = (timeout_ms % 1000) * 1000};
    // An error shows as readable: the read then says what it is.
    return select(net->socket + 1, &set, NULL, NULL, &wait) != 0;
}

int aka_stream_net_read(aka_net_t *net, void *data, size_t len, uint32_t timeout_ms)
{
    if (!readable(net, timeout_ms)) {
        return AKA_NET_WAIT;
    }
    const ssize_t got = esp_tls_conn_read(net->tls, data, len);
    if (got > 0) {
        return (int)got;
    }
    if (got == 0) {
        return AKA_NET_CLOSED;
    }
    const bool again = got == ESP_TLS_ERR_SSL_WANT_READ || got == ESP_TLS_ERR_SSL_WANT_WRITE
                       || (!net->secure && (errno == EAGAIN || errno == EWOULDBLOCK));
    return again ? AKA_NET_WAIT : AKA_NET_ERROR;
}

void aka_stream_net_close(aka_net_t *net)
{
    if (net != NULL) {
        esp_tls_conn_destroy(net->tls);
        aka_stream_port_free(net);
    }
}
