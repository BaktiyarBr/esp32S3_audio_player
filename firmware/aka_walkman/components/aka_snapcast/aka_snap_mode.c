// The mode "netclient:snapcast": its setting, its now-playing session, its place
// on the audio output, and the start and stop of the client's task.
#include <stdio.h>
#include <string.h>

#include "aka_audio.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_snap_idf.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

#define TAG AKA_SNAP_TAG
#define SOURCE "snapcast"
#define TITLE "Snapcast"
#define TASK_CORE 1
#define TASK_PRIORITY 5           // below the player and the output's feed task
#define TASK_STACK_BYTES (32 * 1024) // the decoders; in PSRAM
#define WRITE_TIMEOUT_MS 100 // then the mode's end is looked for
#define WRITE_TRIES 100      // 10 s with a full ring: the output stands
#define NEEDS_PSRAM_MB 1
#define NEEDS_INTERNAL_KB 40 // Wi-Fi's share and the output's DMA buffers

AKA_SETTING(snapcast_server, STRING, "", 0, AKA_SNAP_HOST_MAX - 1, 0);

static aka_snap_inbox_t inbox;
static aka_snap_tap_t tap = {.lock = portMUX_INITIALIZER_UNLOCKED};
static StaticSemaphore_t done_memory;
static aka_snap_client_t *client; // NULL while the mode is off
static TaskHandle_t task;

// ---------------- the audio engine ----------------

// Runs in the feed task.
void aka_snap_audio_tap(void *ctx, const int32_t *frames, size_t n)
{
    (void)ctx;
    (void)frames;
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&tap.lock);
    tap.at_us = now;
    tap.before = tap.total;
    tap.n = n;
    tap.total += n;
    tap.fresh = true;
    portEXIT_CRITICAL(&tap.lock);
}

static bool output_busy(void *ctx)
{
    (void)ctx;
    return aka_audio_is_open();
}

// The tap counts from here: the engine is closed, so it is not running.
static esp_err_t output_open(void *ctx, int rate, int bits)
{
    (void)ctx;
    portENTER_CRITICAL(&tap.lock);
    tap.total = 0;
    tap.fresh = false;
    portEXIT_CRITICAL(&tap.lock);
    const esp_err_t err = aka_audio_open(rate, bits, AKA_AUDIO_CHANNELS, 0);
    if (err == ESP_OK && client != NULL) {
        // The screen is the stream's while it is what is heard.
        (void)aka_session_activate(client->screen);
    }
    return err;
}

// A long lead at a high rate can be more than the ring holds: then this waits
// for the output, which is what keeps the server's pace.
static esp_err_t output_write(void *ctx, const int32_t *frames, size_t n)
{
    (void)ctx;
    esp_err_t err = ESP_ERR_TIMEOUT;
    for (int i = 0; i < WRITE_TRIES && err == ESP_ERR_TIMEOUT; i++) {
        if (atomic_load(&inbox.stop)) {
            return ESP_OK; // the mode ends: what is left is dropped anyway
        }
        err = aka_audio_write(frames, n, WRITE_TIMEOUT_MS); // all or nothing
    }
    return err;
}

static void output_drain(void *ctx)
{
    (void)ctx;
    const esp_err_t err = aka_audio_close();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "close rc=%s", esp_err_to_name(err));
    }
}

static void output_flush(void *ctx)
{
    const esp_err_t err = aka_audio_flush(); // fades out
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "flush rc=%s", esp_err_to_name(err));
    }
    output_drain(ctx);
}

static uint32_t output_underruns(void *ctx)
{
    (void)ctx;
    aka_audio_stats_t stats = {0};
    return aka_audio_stats(&stats) == ESP_OK ? stats.underruns : 0;
}

static int64_t output_now_us(void *ctx)
{
    (void)ctx;
    return esp_timer_get_time();
}

aka_snap_out_t aka_snap_audio_out(void)
{
    return (aka_snap_out_t){.busy = output_busy,
                            .open = output_open,
                            .write = output_write,
                            .flush = output_flush,
                            .drain = output_drain,
                            .underruns = output_underruns,
                            .now_us = output_now_us};
}

// ---------------- what the session asks of the board ----------------

static int player_volume(void *ctx)
{
    (void)ctx;
    return aka_dsp_volume();
}

static void set_player_volume(void *ctx, int volume)
{
    (void)ctx;
    const esp_err_t err = aka_dsp_set_volume(volume);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "volume rc=%s", esp_err_to_name(err));
    }
}

static void notice(void *ctx, const char *text)
{
    (void)ctx;
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

static void publish(void *ctx)
{
    aka_snap_client_t *self = ctx;
    const aka_snap_status_t *status = aka_snap_session_status(&self->session);
    self->info = (aka_session_info_t){.state = status->state};
    snprintf(self->info.title, sizeof(self->info.title), "%s",
             status->name[0] != '\0' ? status->name : TITLE);
    snprintf(self->info.artist, sizeof(self->info.artist), "%s", TITLE);
    snprintf(self->info.format, sizeof(self->info.format), "%s", status->format);
    const esp_err_t err = aka_session_publish(self->screen, &self->info);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "publish rc=%s", esp_err_to_name(err));
    }
}

static void new_stream(void *ctx)
{
    ((aka_snap_client_t *)ctx)->want_name = true;
}

// ---------------- keys and events, from other tasks ----------------

static esp_err_t on_play_pause(void *ctx)
{
    (void)ctx;
    atomic_fetch_add(&inbox.toggles, 1);
    return ESP_OK;
}

// The client sees the player's volume change and reports it.
static esp_err_t on_set_volume(void *ctx, int percent)
{
    (void)ctx;
    return aka_dsp_set_volume(percent); // refuses what is outside 0..100
}

static void on_player_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    const aka_event_play_t *play = data;
    if (id == AKA_EVENT_PLAY_STARTED) {
        atomic_store(&inbox.local_started, true);
    } else if (id == AKA_EVENT_PLAY_ERROR && play->err == ESP_ERR_NOT_ALLOWED) {
        atomic_store(&inbox.local_refused, true);
    }
}

// In the event task, before aka_wifi's task has acted on it.
static void on_link_lost(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    atomic_store(&inbox.link_lost, true);
}

static const int32_t PLAYER_EVENTS[] = {AKA_EVENT_PLAY_STARTED, AKA_EVENT_PLAY_ERROR};

static void unregister_events(void)
{
    (void)esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_link_lost);
    for (size_t i = 0; i < sizeof(PLAYER_EVENTS) / sizeof(PLAYER_EVENTS[0]); i++) {
        (void)esp_event_handler_unregister(AKA_EVENT, PLAYER_EVENTS[i], on_player_event);
    }
}

static esp_err_t register_events(void)
{
    const esp_err_t link = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED,
                                                      on_link_lost, NULL);
    if (link != ESP_OK) {
        return link;
    }
    for (size_t i = 0; i < sizeof(PLAYER_EVENTS) / sizeof(PLAYER_EVENTS[0]); i++) {
        const esp_err_t err = esp_event_handler_register(AKA_EVENT, PLAYER_EVENTS[i],
                                                         on_player_event, NULL);
        if (err != ESP_OK) {
            unregister_events();
            return err;
        }
    }
    return ESP_OK;
}

// ---------------- the mode ----------------

// Gives back what start() took, in reverse; also after half a start.
static void release(void)
{
    (void)aka_audio_remove_tap(aka_snap_audio_tap, NULL);
    unregister_events();
    aka_session_unregister(client->screen);
    heap_caps_free(client);
    client = NULL;
}

static esp_err_t set_up(void)
{
    uint8_t mac[6] = {0};
    esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK) {
        return err;
    }
    snprintf(client->mac, sizeof(client->mac), "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1],
             mac[2], mac[3], mac[4], mac[5]);
    client->socket = -1;
    client->control = -1;
    client->inbox = &inbox;
    client->tap = &tap;
    client->done = xSemaphoreCreateBinaryStatic(&done_memory);
    const aka_session_ops_t ops = {.play_pause = on_play_pause, .set_volume = on_set_volume};
    err = aka_session_register(SOURCE, &ops, &client->screen);
    if (err != ESP_OK) {
        return err;
    }
    const aka_snap_out_t out = aka_snap_audio_out();
    const aka_snap_host_t host = {.volume = player_volume,
                                  .set_volume = set_player_volume,
                                  .notice = notice,
                                  .changed = publish,
                                  .new_stream = new_stream,
                                  .ctx = client};
    aka_snap_session_init(&client->session, &out, &host);
    err = register_events();
    if (err == ESP_OK) {
        err = aka_audio_add_tap(aka_snap_audio_tap, NULL);
    }
    return err;
}

// A setting that cannot be an address fails the switch; an empty one, to be
// searched for, is found out about by the task.
static esp_err_t check_server(void)
{
    char text[AKA_SNAP_HOST_MAX] = "";
    char host[AKA_SNAP_HOST_MAX] = "";
    uint16_t port = 0;
    const esp_err_t err = aka_settings_get_str(AKA_SNAP_SERVER_SETTING, text, sizeof(text));
    if (err != ESP_OK || aka_snap_parse_server(text, host, sizeof(host), &port) != ESP_OK) {
        printf("ERR no server: bad %s\n", AKA_SNAP_SERVER_SETTING);
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static esp_err_t snap_start(void)
{
    esp_err_t err = check_server();
    if (err != ESP_OK) {
        return err;
    }
    // The output and the decoder's memory are the stream's now.
    err = aka_player_stop();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "player stop rc=%s", esp_err_to_name(err));
    }
    client = heap_caps_calloc(1, sizeof(*client), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    atomic_store(&inbox.stop, false);
    atomic_store(&inbox.toggles, 0);
    atomic_store(&inbox.local_started, false);
    atomic_store(&inbox.local_refused, false);
    err = set_up();
    if (err == ESP_OK) {
        err = aka_wifi_acquire(SOURCE);
    }
    if (err != ESP_OK) {
        release();
        return err;
    }
    (void)aka_session_activate(client->screen);
    publish(client);
    if (xTaskCreatePinnedToCoreWithCaps(aka_snap_task, SOURCE, TASK_STACK_BYTES, client,
                                        TASK_PRIORITY, &task, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        != pdPASS) {
        (void)aka_wifi_release(SOURCE);
        release();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t snap_stop(void)
{
    // The task fades the stream out and closes the output on its way out.
    atomic_store(&inbox.stop, true);
    xSemaphoreTake(client->done, portMAX_DELAY);
    vTaskDeleteWithCaps(task);
    task = NULL;
    const int volume = aka_snap_session_leave_volume(&client->session);
    if (volume >= 0) { // what the server turned up does not stay
        set_player_volume(NULL, volume);
        ESP_LOGI(TAG, "volume back to %d", volume);
    }
    release();
    return aka_wifi_release(SOURCE);
}

AKA_MODE_STACK("netclient:snapcast", snap_start, snap_stop,
               {.wifi = true, .psram_mb = NEEDS_PSRAM_MB, .internal_kb = NEEDS_INTERNAL_KB});
