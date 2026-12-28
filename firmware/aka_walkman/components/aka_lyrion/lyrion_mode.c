// Mode "netclient:lyrion": the setting, the session the keys and screens see,
// and what starting and stopping the mode take and give back.
#include <string.h>

#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lyrion_core_priv.h"
#include "lyrion_task.h"
#include "lyrion_text.h"

#define SETTING "lyrion_server"
#define WIFI_REASON "lyrion"
#define WIFI_WAIT_MS 10000
#define WIFI_POLL_MS 100
#define SEARCH_MS 3000
#define PSRAM_MB 2
#define INTERNAL_KB 16

AKA_SETTING(lyrion_server, STRING, "", 0, LYRION_HOST_MAX - 1, 0);

static aka_session_t *session;
static esp_event_handler_instance_t player_events;

static esp_err_t play_pause(void *ctx)
{
    (void)ctx;
    lyrion_task_key(LYRION_KEY_PLAY_PAUSE, 0);
    return ESP_OK;
}

static esp_err_t next(void *ctx)
{
    (void)ctx;
    lyrion_task_key(LYRION_KEY_NEXT, 0);
    return ESP_OK;
}

static esp_err_t prev(void *ctx)
{
    (void)ctx;
    lyrion_task_key(LYRION_KEY_PREV, 0);
    return ESP_OK;
}

// Set here, at once, as for the local player; the server is told which way.
static esp_err_t set_volume(void *ctx, int percent)
{
    (void)ctx;
    const int before = aka_dsp_volume();
    const esp_err_t err = aka_dsp_set_volume(percent);
    if (err == ESP_OK && percent != before) {
        lyrion_task_key(LYRION_KEY_VOLUME, percent > before ? 1 : -1);
    }
    return err;
}

// A track started on the player itself: it is what plays now.
static void local_started(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    if (id == AKA_EVENT_PLAY_STARTED || id == AKA_EVENT_PLAY_TRACK_CHANGED) {
        lyrion_task_yield();
    }
}

static void end_session(void)
{
    if (player_events != NULL) {
        esp_event_handler_instance_unregister(AKA_EVENT, ESP_EVENT_ANY_ID, player_events);
        player_events = NULL;
    }
    aka_session_unregister(session); // NULL is allowed
    session = NULL;
}

static esp_err_t begin_session(void)
{
    static const aka_session_ops_t OPS = {
        .play_pause = play_pause, .next = next, .prev = prev, .set_volume = set_volume};
    esp_err_t err = aka_session_register(LYRION_SOURCE, &OPS, &session);
    if (err == ESP_OK) {
        err = esp_event_handler_instance_register(AKA_EVENT, ESP_EVENT_ANY_ID, local_started, NULL,
                                                  &player_events);
    }
    return err;
}

static void leave_wifi(void)
{
    aka_wifi_streaming(false);
    aka_wifi_release(WIFI_REASON);
}

// With no address set there has to be a server that answers.
static esp_err_t check_server(const char *server)
{
    if (server[0] != '\0') {
        char host[LYRION_HOST_MAX];
        uint16_t port = 0;
        if (lyrion_text_address(server, LYRION_PORT, host, &port)) {
            return ESP_OK;
        }
        ESP_LOGE(LYRION_TAG, "ERR bad server: setting " SETTING " is host or host:port");
        return ESP_ERR_INVALID_ARG;
    }
    for (int waited = 0; !aka_wifi_is_up() && waited < WIFI_WAIT_MS; waited += WIFI_POLL_MS) {
        vTaskDelay(pdMS_TO_TICKS(WIFI_POLL_MS));
    }
    // Still joining: the network task looks once it is there.
    if (!aka_wifi_is_up() || lyrion_task_find(SEARCH_MS)) {
        return ESP_OK;
    }
    ESP_LOGE(LYRION_TAG, "ERR no server: none answers and setting " SETTING " is empty");
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t lyrion_start(void)
{
    char server[LYRION_HOST_MAX] = "";
    esp_err_t err = aka_settings_get_str(SETTING, server, sizeof(server));
    // The console quotes with "" only: '' typed there is meant as empty too.
    if (err == ESP_OK && strcmp(server, "''") == 0) {
        server[0] = '\0';
    }
    if (err == ESP_OK) {
        err = aka_wifi_acquire(WIFI_REASON);
    }
    if (err != ESP_OK) {
        return err;
    }
    aka_wifi_streaming(true);
    err = check_server(server);
    if (err == ESP_OK) {
        err = begin_session();
    }
    if (err == ESP_OK) {
        const esp_err_t stopped = aka_player_stop(); // the output is ours now
        if (stopped != ESP_OK) {
            ESP_LOGW(LYRION_TAG, "player stop rc=%s", esp_err_to_name(stopped));
        }
        err = lyrion_task_start(server, session);
    }
    if (err == ESP_OK) {
        err = aka_session_activate(session);
    }
    if (err != ESP_OK) {
        lyrion_task_stop(); // does nothing if it did not start
        end_session();
        leave_wifi();
    }
    return err;
}

static esp_err_t lyrion_stop(void)
{
    lyrion_task_stop();
    end_session();
    leave_wifi();
    return ESP_OK;
}

// BLE is off beside it: with both there is no internal RAM to decode in.
AKA_MODE_STACK("netclient:lyrion", lyrion_start, lyrion_stop,
               {.wifi = true, .psram_mb = PSRAM_MB, .internal_kb = INTERNAL_KB});
