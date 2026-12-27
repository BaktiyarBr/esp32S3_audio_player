// The POST on the board. TLS's buffers are in PSRAM (sdkconfig.defaults); what
// the sockets and the client take from internal memory is small, and nothing is
// tried when little of that is left.
#include <stdio.h>
#include <string.h>

#include "aka_scrobble_port.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"

#define TIMEOUT_MS 15000
#define RECEIVE_BYTES 2048
#define SEND_BYTES 1024
#define INTERNAL_MIN_BYTES (24 * 1024) // free internal memory before a request
#define AUTH_BYTES 160

#define TAG AKA_SCROBBLE_TAG

// Internal memory is the scarce one: what is left of it around a request, the
// lowest since the start included.
static void log_memory(const char *when)
{
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(TAG, "%s heap_int=%u largest=%u min=%u", when,
             (unsigned)heap_caps_get_free_size(caps),
             (unsigned)heap_caps_get_largest_free_block(caps),
             (unsigned)heap_caps_get_minimum_free_size(caps));
}

static esp_err_t exchange(esp_http_client_handle_t client,
                          const aka_scrobble_request_t *request, int *status, char *answer,
                          size_t size)
{
    esp_err_t err = esp_http_client_open(client, (int)request->length);
    if (err != ESP_OK) {
        return err;
    }
    log_memory("connected"); // TLS's buffers are taken by now
    size_t sent = 0;
    while (sent < request->length) {
        const int wrote =
            esp_http_client_write(client, request->body + sent, (int)(request->length - sent));
        if (wrote <= 0) {
            return ESP_FAIL;
        }
        sent += (size_t)wrote;
    }
    if (esp_http_client_fetch_headers(client) < 0) {
        return ESP_FAIL;
    }
    *status = esp_http_client_get_status_code(client);
    const int read = esp_http_client_read_response(client, answer, (int)size - 1);
    answer[read > 0 ? read : 0] = '\0';
    return *status > 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t set_headers(esp_http_client_handle_t client,
                             const aka_scrobble_request_t *request)
{
    esp_err_t err = esp_http_client_set_header(client, "Content-Type", request->content_type);
    if (err == ESP_OK && request->token != NULL) {
        char value[AUTH_BYTES];
        snprintf(value, sizeof(value), "Token %s", request->token);
        err = esp_http_client_set_header(client, "Authorization", value);
        memset(value, 0, sizeof(value));
    }
    return err;
}

esp_err_t aka_scrobble_port_post(const aka_scrobble_request_t *request, int *status,
                                 char *answer, size_t size)
{
    *status = 0;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < INTERNAL_MIN_BYTES) {
        return ESP_ERR_NO_MEM;
    }
    const esp_http_client_config_t config = {
        .url = request->url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = TIMEOUT_MS,
        .buffer_size = RECEIVE_BYTES,
        .buffer_size_tx = SEND_BYTES,
        .user_agent = "aka_walkman",
        .crt_bundle_attach = esp_crt_bundle_attach, // for https
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = set_headers(client, request);
    if (err == ESP_OK) {
        err = exchange(client, request, status, answer, size);
    }
    if (err != ESP_OK) {
        // The URL and the headers stay out of the log.
        ESP_LOGW(TAG, "no answer rc=%s", esp_err_to_name(err));
        log_memory("failed");
    }
    esp_http_client_cleanup(client);
    return err;
}
