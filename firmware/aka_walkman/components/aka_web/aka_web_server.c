// The server's life. It runs while the player is on a network, on port 80. In
// the "setup" mode port 80 is the Wi-Fi setup page's (aka_wifi), so it runs on
// port 8080 of the setup access point instead. Otherwise it does not run.
//
// Who else starts a server on port 80 is noticed by wrapping httpd_start (see
// CMakeLists.txt): ours is stopped first, so that theirs can have the port.
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "aka_events.h"
#include "aka_library.h"
#include "aka_mode.h"
#include "aka_module.h"
#include "aka_settings.h"
#include "aka_shutdown.h"
#include "aka_web_access.h"
#include "aka_web_handlers.h"
#include "aka_web_http.h"
#include "aka_web_net.h"
#include "aka_web_server.h"
#include "aka_wifi.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#define TAG AKA_WEB_TAG
#define HTTP_PORT 80
#define SETUP_PORT 8080
#define CONTROL_PORT 32769 // the setup page's server has the default, 32768
#define SERVER_STACK_BYTES 8192
#define SERVER_SOCKETS 5
#define HEADER_BYTES 3072 // a Destination header can be 1.6 kB
// For the headers, and for a body that is not an upload.
#define REQUEST_LIMIT_US (10 * 1000000LL)
#define RECV_TIMEOUT_S 2
#define SERVER_PRIORITY 2 // below the player
#define CONTROL_STACK_BYTES 4096
#define CONTROL_PRIORITY 2
#define CORE 0
#define PSRAM_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
// After aka_wifi (840), before aka_mode (860) may start "setup".
#define MODULE_PRIORITY 845
#define SHUTDOWN_PRIORITY 120 // before the card is unmounted
#define SETTLE_MS 100         // the event's other handlers run first
#define RESCAN_QUIET_US (10 * 1000 * 1000)
#define WAKE_NETWORK 0x1u
#define WAKE_RESCAN 0x2u

// The first password is made on the player; the API never gives it out.
AKA_SETTING(web_password, STRING, "", 0, AKA_WEB_PASSWORD_MAX, AKA_SETTING_SECRET);

static SemaphoreHandle_t lock; // of the three below
static httpd_handle_t server;
static int port; // of `server`, 0 if it does not run
static httpd_handle_t other_server; // somebody else's on port 80
static atomic_bool stopping;
static atomic_bool transferring;
// Of the request being read; the server task alone uses these.
static int64_t limit_us; // 0: no request under way
static int limit_fd = -1;
static TaskHandle_t control;
static esp_timer_handle_t rescan_timer;

esp_err_t __real_httpd_start(httpd_handle_t *handle, const httpd_config_t *config);
esp_err_t __real_httpd_stop(httpd_handle_t handle);
esp_err_t __wrap_httpd_start(httpd_handle_t *handle, const httpd_config_t *config);
esp_err_t __wrap_httpd_stop(httpd_handle_t handle);

bool aka_web_server_stopping(void)
{
    return atomic_load(&stopping);
}

void aka_web_server_set_transferring(bool on)
{
    atomic_store(&transferring, on);
}

bool aka_web_transferring(void)
{
    return atomic_load(&transferring);
}

static void wake(uint32_t why)
{
    if (control != NULL) {
        (void)xTaskNotify(control, why, eSetBits);
    }
}

void aka_web_server_files_changed(void)
{
    if (rescan_timer == NULL) {
        return;
    }
    (void)esp_timer_stop(rescan_timer); // an error: it was not running
    const esp_err_t err = esp_timer_start_once(rescan_timer, RESCAN_QUIET_US);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "rescan timer rc=%s", esp_err_to_name(err));
    }
}

// ---------------- connections ----------------

// The server has one task and reads what a handler left unread without asking
// whether it should stop. So every read and write goes through these two: they
// fail once the server is stopping, and a read also when the request has had
// its time, however slowly the bytes trickle in.
static int guarded_recv(httpd_handle_t handle, int fd, char *buffer, size_t len, int flags)
{
    (void)handle;
    const int64_t now = esp_timer_get_time();
    if (limit_us == 0 || fd != limit_fd) {
        limit_fd = fd;
        limit_us = now + REQUEST_LIMIT_US;
    }
    if (aka_web_server_stopping() || now > limit_us) {
        return HTTPD_SOCK_ERR_FAIL;
    }
    const int got = recv(fd, buffer, len, flags);
    if (got >= 0) {
        return got;
    }
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT
                                                                     : HTTPD_SOCK_ERR_FAIL;
}

static int guarded_send(httpd_handle_t handle, int fd, const char *data, size_t len, int flags)
{
    (void)handle;
    if (aka_web_server_stopping()) {
        return HTTPD_SOCK_ERR_FAIL;
    }
    const int sent = send(fd, data, len, flags);
    if (sent >= 0) {
        return sent;
    }
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT
                                                                     : HTTPD_SOCK_ERR_FAIL;
}

static esp_err_t guard_session(httpd_handle_t handle, int fd)
{
    if (fd == limit_fd) {
        limit_us = 0;
    }
    ESP_RETURN_ON_ERROR(httpd_sess_set_recv_override(handle, fd, guarded_recv), TAG, "recv");
    return httpd_sess_set_send_override(handle, fd, guarded_send);
}

void aka_web_server_long_body(void)
{
    limit_us = INT64_MAX;
}

// ---------------- requests ----------------

// Whether the address is `prefix`, or lies below it.
static bool below(const char *uri, const char *prefix)
{
    const size_t len = strlen(prefix);
    return strncmp(uri, prefix, len) == 0
           && (uri[len] == '\0' || uri[len] == '/' || uri[len] == '?');
}

// The path limit of 511 bytes, every byte percent-encoded, behind "/api/files/upload".
_Static_assert(CONFIG_HTTPD_MAX_URI_LEN >= 1600, "long paths need a longer URI");

// Every request comes through here, and none gets past the access check.
static esp_err_t answer(httpd_req_t *req)
{
    const bool change = req->method != HTTP_GET && req->method != HTTP_HEAD
                        && req->method != HTTP_OPTIONS && req->method != HTTP_PROPFIND;
    esp_err_t result = ESP_OK;
    if (!aka_web_admit(req, change, &result)) {
        return result;
    }
    if (below(req->uri, AKA_WEB_DAV_PREFIX)) {
        return aka_web_dav_handle(req);
    }
    if (strncmp(req->uri, AKA_WEB_FILES_PREFIX, strlen(AKA_WEB_FILES_PREFIX)) == 0) {
        return aka_web_files_handle(req);
    }
    if (below(req->uri, AKA_WEB_UPDATE_PREFIX)) {
        return aka_web_update_handle(req);
    }
    if (strncmp(req->uri, "/api/", 5) == 0) {
        return aka_web_api_handle(req);
    }
    return aka_web_static_handle(req);
}

static esp_err_t route(httpd_req_t *req)
{
    limit_fd = httpd_req_to_sockfd(req);
    limit_us = esp_timer_get_time() + REQUEST_LIMIT_US;
    aka_web_begin(req);
    esp_err_t result = answer(req);
    // A body left unread would be read by the server itself, under a time limit
    // that would then stay on for the connection's next request.
    if (result == ESP_OK && !aka_web_drain(req)) {
        result = ESP_FAIL;
    }
    limit_us = 0; // for what the server itself still reads
    return result;
}

// ---------------- start and stop (lock held) ----------------

static void log_memory(const char *what, int at)
{
    ESP_LOGI(TAG, "%s port=%d heap_int=%u largest=%u", what, at,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

static void stop_server(void)
{
    if (server == NULL) {
        return;
    }
    atomic_store(&stopping, true);
    aka_web_store_stop(true);
    const esp_err_t err = __real_httpd_stop(server);
    atomic_store(&stopping, false);
    aka_web_store_stop(false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stop rc=%s", esp_err_to_name(err));
    }
    log_memory("server down", port);
    server = NULL;
    port = 0;
}

static void start_server(int at)
{
    // A phone that leaves in the middle of something is not worth a warning.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
    esp_log_level_set("httpd_parse", ESP_LOG_ERROR);
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = SERVER_STACK_BYTES;
    config.task_caps = PSRAM_CAPS;
    config.core_id = CORE;
    config.task_priority = SERVER_PRIORITY;
    config.server_port = (uint16_t)at;
    config.ctrl_port = CONTROL_PORT;
    config.max_open_sockets = SERVER_SOCKETS;
    config.max_uri_handlers = 1;
    config.max_resp_headers = 12;
    config.max_req_hdr_len = HEADER_BYTES;
    config.recv_wait_timeout = RECV_TIMEOUT_S;
    config.lru_purge_enable = true;
    config.open_fn = guard_session;
    config.uri_match_fn = httpd_uri_match_wildcard;
    esp_err_t err = __real_httpd_start(&server, &config);
    if (err == ESP_OK) {
        const httpd_uri_t all = {.uri = "/*", .method = HTTP_ANY, .handler = route};
        err = httpd_register_uri_handler(server, &all);
        if (err != ESP_OK) {
            (void)__real_httpd_stop(server);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start port=%d rc=%s", at, esp_err_to_name(err));
        server = NULL;
        return;
    }
    port = at;
    log_memory("server up", port);
}

// The port the server should be on now, 0 for none. An interface has to be up
// first: before that there may be no TCP/IP at all.
static int wanted_port(void)
{
    aka_web_net_t net;
    if (strcmp(aka_mode_current(), "setup") == 0) {
        if (!aka_wifi_is_up()) {
            // Only the access point can tell that the network code is there.
            wifi_mode_t mode = WIFI_MODE_NULL;
            if (esp_wifi_get_mode(&mode) != ESP_OK
                || (mode != WIFI_MODE_AP && mode != WIFI_MODE_APSTA)) {
                return 0;
            }
        }
        aka_web_net_read(&net);
        return net.access_point[0] != '\0' ? SETUP_PORT : 0;
    }
    return aka_wifi_is_up() && other_server == NULL ? HTTP_PORT : 0;
}

static void reconcile(void)
{
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    const int want = wanted_port();
    if (want != port) {
        stop_server();
        if (want != 0) {
            start_server(want);
        }
    }
    (void)xSemaphoreGive(lock);
}

// ---------------- the other server on port 80 ----------------

esp_err_t __wrap_httpd_start(httpd_handle_t *handle, const httpd_config_t *config)
{
    if (lock == NULL || config == NULL || config->server_port != HTTP_PORT) {
        return __real_httpd_start(handle, config);
    }
    (void)xSemaphoreTake(lock, portMAX_DELAY);
    if (port == HTTP_PORT) {
        stop_server();
    }
    const esp_err_t err = __real_httpd_start(handle, config);
    other_server = err == ESP_OK ? *handle : NULL;
    (void)xSemaphoreGive(lock);
    return err;
}

esp_err_t __wrap_httpd_stop(httpd_handle_t handle)
{
    const esp_err_t err = __real_httpd_stop(handle);
    if (lock != NULL && handle != NULL) {
        (void)xSemaphoreTake(lock, portMAX_DELAY);
        const bool was_other = handle == other_server;
        if (was_other) {
            other_server = NULL;
        }
        (void)xSemaphoreGive(lock);
        if (was_other) {
            wake(WAKE_NETWORK);
        }
    }
    return err;
}

// ---------------- what happens elsewhere ----------------

static void control_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t why = 0;
        (void)xTaskNotifyWait(0, UINT32_MAX, &why, portMAX_DELAY);
        if ((why & WAKE_NETWORK) != 0) {
            vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
            reconcile();
        }
        if ((why & WAKE_RESCAN) != 0 && !aka_web_update_installing()) {
            const esp_err_t err = aka_library_scan_start();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "library scan rc=%s", esp_err_to_name(err));
            }
        }
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    const bool ours = base == AKA_EVENT ? id == AKA_EVENT_WIFI_UP || id == AKA_EVENT_WIFI_DOWN
                                              || id == AKA_EVENT_MODE_CHANGED
                                        : id == WIFI_EVENT_AP_START || id == WIFI_EVENT_AP_STOP;
    if (ours) {
        wake(WAKE_NETWORK);
    }
}

static void rescan_due(void *arg)
{
    (void)arg;
    wake(WAKE_RESCAN);
}

static esp_err_t stop_for_shutdown(void)
{
    if (lock != NULL) {
        (void)xSemaphoreTake(lock, portMAX_DELAY);
        stop_server();
        (void)xSemaphoreGive(lock);
    }
    return ESP_OK;
}

static esp_err_t web_init(void)
{
    lock = xSemaphoreCreateMutex();
    if (lock == NULL
        || xTaskCreatePinnedToCoreWithCaps(control_task, "aka_web", CONTROL_STACK_BYTES, NULL,
                                           CONTROL_PRIORITY, &control, CORE, PSRAM_CAPS)
               != pdPASS) {
        control = NULL;
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t args = {.callback = rescan_due, .name = "web_rescan"};
    ESP_RETURN_ON_ERROR(esp_timer_create(&args, &rescan_timer), TAG, "timer");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL),
                        TAG, "events");
    return esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
}

AKA_MODULE(aka_web, web_init, MODULE_PRIORITY);
AKA_SHUTDOWN(aka_web, stop_for_shutdown, SHUTDOWN_PRIORITY);
