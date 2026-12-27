// The Update page. The two files go into the card's update folder and ticket
// 029 installs them (aka_ota_run): the signature, the board, the version and the
// rollback are checked there and nowhere else. Nothing here writes to flash.
//   PUT  /api/update/aka_walkman.bin
//   PUT  /api/update/aka_walkman.sig
//   POST /api/update            installs what was just sent
//   GET  /api/update            how far it is
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_wifi.h"
#include "aka_web_handlers.h"
#include "aka_web_http.h"
#include "sdkconfig.h"

#if CONFIG_AKA_OTA

#include "aka_ota.h"
#include "aka_ota_files.h"
#include "aka_player.h"
#include "aka_screen_extra.h"
#include "aka_shutdown.h"
#include "aka_ui.h"
#include "aka_web_transfer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TAG AKA_WEB_TAG
#define WIFI_REASON "web-update"
#define BIN_PATH AKA_OTA_UPDATE_DIR "/" AKA_OTA_IMAGE_NAME
#define SIG_PATH AKA_OTA_UPDATE_DIR "/" AKA_OTA_SIG_NAME
#define IMAGE_MAX_BYTES (6u * 1024 * 1024) // an application slot
// As for the player's own update task: the signature check, and flash writes.
#define TASK_STACK_BYTES 8192
#define TASK_PRIORITY 2
#define TASK_CORE 0
#define RESTART_DELAY_MS 2000 // the page asks once more meanwhile
#define RESTART_SHUTDOWN_MS 3000

typedef enum {
    STATE_IDLE,
    STATE_INSTALLING,
    STATE_DONE,
    STATE_FAILED,
} state_t;

// Shared by the server task and the install task.
static atomic_int state = STATE_IDLE;
static atomic_int percent;
static atomic_int outcome = AKA_OTA_NO_FILE;
// The server task's, and the install task's while installing: what was sent
// through this page since the start or the last install.
static bool have_bin;
static bool have_sig;

bool aka_web_update_installing(void)
{
    const int now = atomic_load(&state);
    return now == STATE_INSTALLING || now == STATE_DONE;
}

static void progress(void *ctx, int now)
{
    (void)ctx;
    // The screen only once the image has passed every check.
    if (now != atomic_exchange(&percent, now) && now > AKA_OTA_PERCENT_CHECKED) {
        (void)aka_ui_progress(now, now < 100 ? "Installing" : "Restarting");
    }
}

// Whether the files are at fault, so that trying them again is pointless.
static bool bad_files(aka_ota_result_t result)
{
    return result == AKA_OTA_SIG_MISSING || result == AKA_OTA_SIG_INVALID
           || result == AKA_OTA_BOARD_MISMATCH || result == AKA_OTA_NOT_NEWER
           || result == AKA_OTA_SIZE_MISMATCH || result == AKA_OTA_TOO_LARGE;
}

static void install_task(void *arg)
{
    (void)arg;
    // aka_pm does not know of this install. A held Wi-Fi keeps it from putting
    // the player to sleep. Auto-off heeds no hold: should the network go and
    // auto-off fall due before the install ends, the old version stays.
    const esp_err_t held = aka_wifi_acquire(WIFI_REASON);
    if (held != ESP_OK) {
        ESP_LOGW(TAG, "wifi hold rc=%s", esp_err_to_name(held));
    }
    // Fades out. An error only says that nothing was playing.
    (void)aka_player_stop();
    const aka_ota_result_t result = aka_ota_run(true, progress, NULL);
    atomic_store(&outcome, (int)result);
    if (result == AKA_OTA_OK) {
        atomic_store(&state, STATE_DONE);
        vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
        aka_shutdown_run(RESTART_SHUTDOWN_MS);
        esp_restart();
    }
    if (bad_files(result)) {
        // Left there, the player would try them again at every start.
        (void)unlink(BIN_PATH);
        (void)unlink(SIG_PATH);
        have_bin = false;
        have_sig = false;
    }
    if (held == ESP_OK) {
        (void)aka_wifi_release(WIFI_REASON);
    }
    (void)aka_ui_error("E03");
    aka_ui_redraw();
    ESP_LOGI(TAG, "install task stack_free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&state, STATE_FAILED);
    vTaskDelete(NULL);
}

static esp_err_t send_state(httpd_req_t *req)
{
    static const char *const STATES[] = {"idle", "installing", "done", "failed"};
    const int now = atomic_load(&state);
    char body[160];
    snprintf(body, sizeof(body), "{\"state\":\"%s\",\"percent\":%d,\"result\":\"%s\"}",
             STATES[now], atomic_load(&percent),
             now == STATE_DONE     ? "update ok"
             : now == STATE_FAILED ? aka_ota_result_text((aka_ota_result_t)atomic_load(&outcome))
                                   : "");
    return aka_web_reply(req, "200 OK", AKA_WEB_JSON_TYPE, body);
}

static esp_err_t install(httpd_req_t *req)
{
    if (!have_bin || !have_sig) {
        return aka_web_error(req, "409 Conflict", "send the .bin and the .sig first");
    }
    atomic_store(&percent, 0);
    atomic_store(&state, STATE_INSTALLING);
    if (xTaskCreatePinnedToCore(install_task, "web_ota", TASK_STACK_BYTES, NULL, TASK_PRIORITY,
                                NULL, TASK_CORE)
        != pdPASS) {
        atomic_store(&state, STATE_IDLE);
        return aka_web_error(req, "503 Service Unavailable", "no memory");
    }
    return aka_web_reply(req, "202 Accepted", AKA_WEB_JSON_TYPE, "{\"ok\":true}");
}

// One of the two files; `have` says that it arrived whole.
static esp_err_t take(httpd_req_t *req, const char *path, uint32_t most, bool *have)
{
    esp_err_t result = ESP_OK;
    bool created = false;
    uint32_t bytes = 0;
    *have = false;
    if (!aka_web_length(req, &bytes)) {
        return aka_web_error(req, "411 Length Required", "length needed");
    }
    if (bytes > most) {
        return aka_web_error(req, "413 Content Too Large", "too large for an update");
    }
    if (mkdir(AKA_OTA_UPDATE_DIR, 0777) != 0 && errno != EEXIST) {
        return aka_web_fs_error(req, AKA_WEB_FS_ERROR);
    }
    if (!aka_web_receive(req, path, &created, &result)) {
        return result;
    }
    *have = true;
    return aka_web_reply(req, "201 Created", AKA_WEB_JSON_TYPE, "{\"ok\":true}");
}

esp_err_t aka_web_update_handle(httpd_req_t *req)
{
    const char *rest = req->uri + strlen(AKA_WEB_UPDATE_PREFIX);
    const size_t len = strcspn(rest, "?");
    if (len == 0 && req->method == HTTP_GET) {
        return send_state(req);
    }
    if (aka_web_update_installing()) {
        return aka_web_error(req, "409 Conflict", "an update is being installed");
    }
    esp_err_t result = ESP_OK;
    if (!aka_web_card(req, &result)) {
        return result;
    }
    if (len == 0 && req->method == HTTP_POST) {
        return install(req);
    }
    const bool put = req->method == HTTP_PUT || req->method == HTTP_POST;
    if (put && strcmp(rest, "/" AKA_OTA_IMAGE_NAME) == 0) {
        return take(req, BIN_PATH, IMAGE_MAX_BYTES, &have_bin);
    }
    if (put && strcmp(rest, "/" AKA_OTA_SIG_NAME) == 0) {
        return take(req, SIG_PATH, AKA_OTA_SIG_BYTES, &have_sig);
    }
    return aka_web_error(req, "404 Not Found",
                         "send " AKA_OTA_IMAGE_NAME " and " AKA_OTA_SIG_NAME);
}

#else // a build without updates

bool aka_web_update_installing(void)
{
    return false;
}

esp_err_t aka_web_update_handle(httpd_req_t *req)
{
    return aka_web_error(req, "501 Not Implemented", "this build has no updates");
}

#endif
