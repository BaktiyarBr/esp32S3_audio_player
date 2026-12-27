// The control task: it starts the receiver, takes it down again, and acts on
// what upstream's tasks, the player's keys and the network report. Its stack is
// in PSRAM, so it must not touch flash: what needs NVS is done at the start by a
// short-lived task with an internal stack.
#include <stdatomic.h>
#include <stdio.h>

#include "aka_airplay_priv.h"
#include "aka_ap_glue.h"
#include "aka_ap_output.h"
#include "aka_ap_port.h"
#include "aka_ap_session.h"
#include "aka_ap_volume.h"
#include "aka_ap_wrap.h"
#include "aka_ble.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_mode.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "dacp_client.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "hap.h"
#include "audio_receiver.h"
#include "mdns.h"
#include "mdns_airplay.h"
#include "ntp_clock.h"
#include "ptp_clock.h"
#include "rtsp_handlers.h"
#include "rtsp_server.h"

#define TAG "airplay"
#define WIFI_REASON "airplay"
#define DEFAULT_NAME "aka_walkman"
#define QUEUE_LENGTH 16
// The RSA setup of the server runs here.
#define STACK_BYTES 10240
#define NVS_STACK_BYTES 6144
#define PRIORITY 4
#define TICK_MS 50
#define POSITION_MS 1000u
#define STATS_MS 10000u
#define ASK_PAUSE_MS 3000u // a shorter pause is the sender changing tracks
#define POST_WAIT_MS 100
// The mode manager gives stop_fn 5 s; the RTSP tasks get most of it.
#define RTSP_END_MS 3000
#define TASKS_END_MS 1000

// audio_receiver.c and dacp_client.c: patched in.
void audio_receiver_deinit(void);
void dacp_deinit(void);
bool dacp_can_send(void);

// Kept once made, so that a late post never finds them gone.
static QueueHandle_t queue;
static SemaphoreHandle_t answered; // the start's result is in, or all is down
static atomic_bool accepting;
static esp_err_t start_result;
static TaskHandle_t task;

// The control task's own.
static struct {
    aka_ap_volume_t volume;
    bool server;        // the RTSP server was started
    bool network;       // Wi-Fi is up
    bool session;       // a sender's stream is up
    bool paused;        // the sender paused it
    uint32_t paused_ms; // when
    bool streaming;     // told aka_wifi_streaming(true)
    uint32_t position_ms; // of the last tick
    uint32_t stats_ms;    // of the last stats line
    bool leaving;         // the local mode was asked for, because of Bluetooth
    esp_event_handler_instance_t on_wifi_up;
    esp_event_handler_instance_t on_wifi_down;
    esp_event_handler_instance_t on_setting;
} state;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void aka_ap_ctrl_post(const aka_ap_msg_t *msg)
{
    if (!atomic_load(&accepting)) {
        return;
    }
    if (xQueueSend(queue, msg, pdMS_TO_TICKS(POST_WAIT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "busy, message %d lost", (int)msg->type);
    }
}

// ---------------- events (event loop task) ----------------

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    aka_ap_msg_t msg = {0};
    switch (id) {
    case AKA_EVENT_WIFI_UP:
        msg.type = AKA_AP_MSG_WIFI_UP;
        break;
    case AKA_EVENT_WIFI_DOWN:
        msg.type = AKA_AP_MSG_WIFI_DOWN;
        break;
    case AKA_EVENT_SETTING_CHANGED:
        msg.type = AKA_AP_MSG_SETTINGS;
        break;
    default:
        return;
    }
    aka_ap_ctrl_post(&msg);
}

static esp_err_t listen(int32_t id, esp_event_handler_instance_t *instance)
{
    return esp_event_handler_instance_register(AKA_EVENT, id, on_event, NULL, instance);
}

static void unlisten(int32_t id, esp_event_handler_instance_t *instance)
{
    if (*instance != NULL) {
        (void)esp_event_handler_instance_unregister(AKA_EVENT, id, *instance);
        *instance = NULL;
    }
}

static void unlisten_all(void)
{
    unlisten(AKA_EVENT_WIFI_UP, &state.on_wifi_up);
    unlisten(AKA_EVENT_WIFI_DOWN, &state.on_wifi_down);
    unlisten(AKA_EVENT_SETTING_CHANGED, &state.on_setting);
}

// ---------------- the network ----------------

static void unadvertise(void)
{
    // Not there, or mDNS itself already gone with Wi-Fi: nothing to report.
    (void)mdns_service_remove("_airplay", "_tcp");
    (void)mdns_service_remove("_raop", "_tcp");
}

static void advertise(void)
{
    const esp_err_t err = mdns_init(); // ESP_OK if aka_wifi already did
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mdns rc=%s", esp_err_to_name(err));
        return;
    }
    unadvertise();
    mdns_airplay_init();
    ESP_LOGI(TAG, "advertised");
}

static void network_up(void)
{
    // PTP joins a multicast group, which a lost connection forgets.
    ptp_clock_stop();
    aka_ap_tasks_reap();
    esp_err_t err = ptp_clock_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "clock rc=%s", esp_err_to_name(err));
    }
    if (!state.server) {
        err = rtsp_server_start();
        state.server = err == ESP_OK;
        if (!state.server) {
            ESP_LOGE(TAG, "server rc=%s", esp_err_to_name(err));
            return;
        }
    }
    advertise();
    if (state.session && !state.network) {
        ESP_LOGI(TAG, "network back");
    }
    state.network = true;
    aka_ap_output_hold(AKA_AP_HOLD_NETWORK, false);
}

// What the sender had asked for is not carried out in silence, to be heard
// all at once later.
static void cancel_rise(void)
{
    state.volume = aka_ap_volume_cancel(state.volume);
}

// Back to the player's own volume, if the sender left it louder.
static void give_volume_back(void)
{
    cancel_rise(); // first: it ends even if the DAC cannot be written
    const int own = aka_ap_volume_leave(state.volume, aka_dsp_volume());
    if (own >= 0) {
        const esp_err_t err = aka_dsp_set_volume(own);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "volume rc=%s", esp_err_to_name(err));
            return; // the louder level is still not saved
        }
    }
    aka_ap_wrap_volume(aka_dsp_volume(), aka_dsp_volume());
}

static void network_down(void)
{
    if (!state.network) {
        return;
    }
    state.network = false;
    aka_ap_output_hold(AKA_AP_HOLD_NETWORK, true);
    cancel_rise();
    ESP_LOGW(TAG, "network lost");
}

// ---------------- the sender's stream ----------------

static void print_stats(void)
{
    uint32_t underruns = 0;
    uint32_t buffer_ms = 0;
    aka_ap_output_stats(&underruns, &buffer_ms);
    ESP_LOGI(TAG, "stats underruns=%u buffer_ms=%u peak=%u", (unsigned)underruns,
             (unsigned)buffer_ms, (unsigned)aka_ap_output_take_peak());
    state.stats_ms = now_ms();
}

static void set_streaming(bool on)
{
    if (state.streaming != on) {
        state.streaming = on;
        aka_wifi_streaming(on); // no modem sleep meanwhile
    }
}

// The local player has the output, and with it the screen, keys and volume.
static bool local_has_it(void)
{
    return (aka_ap_output_holds() & AKA_AP_HOLD_LOCAL) != 0;
}

// A sender connected: from here it can only turn down, for a while. The same
// ends a rise it had asked for.
static void guard_volume(void)
{
    state.volume = aka_ap_volume_guard(state.volume, now_ms());
}

// The local player stops, and the audio engine is free for the sender.
static void take_engine(void)
{
    const esp_err_t err = aka_player_stop();
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "player stop rc=%s", esp_err_to_name(err));
    }
    aka_ap_output_hold(AKA_AP_HOLD_LOCAL, false);
}

static void on_playing(void)
{
    const bool first = !state.session;
    const bool resumed = first || state.paused;
    // A short pause is a change of track, not the user asking to hear it again.
    const bool asked = first || (resumed && now_ms() - state.paused_ms >= ASK_PAUSE_MS);
    if (first) {
        take_engine();
        guard_volume();
        state.session = true;
        aka_ap_output_session(true);
        state.stats_ms = now_ms();
        ESP_LOGI(TAG, "playing");
    } else if (asked && local_has_it()) {
        take_engine(); // the sender asked again after the local player had it
        guard_volume();
    }
    state.paused = false;
    if (local_has_it()) {
        aka_ap_session_state(AKA_SESSION_PLAYING, false, now_ms());
        return;
    }
    if (asked) {
        aka_ap_output_hold(AKA_AP_HOLD_USER, false);
    }
    set_streaming(true);
    const bool muted = (aka_ap_output_holds() & AKA_AP_HOLD_USER) != 0;
    aka_ap_session_state(muted ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING, true, now_ms());
}

static void on_paused(void)
{
    if (!state.session) {
        return;
    }
    if (!state.paused) {
        state.paused = true;
        state.paused_ms = now_ms();
    }
    set_streaming(false);
    cancel_rise();
    aka_ap_session_state(AKA_SESSION_PAUSED, !local_has_it(), now_ms());
    print_stats();
}

static void on_disconnected(void)
{
    give_volume_back(); // what it had asked for ends with it
    if (!state.session) {
        return;
    }
    print_stats();
    state.session = false;
    state.paused = false;
    set_streaming(false);
    aka_ap_output_session(false);
    aka_ap_output_hold(AKA_AP_HOLD_LOCAL | AKA_AP_HOLD_USER, false);
    aka_ap_session_end();
    ESP_LOGI(TAG, "sender gone");
}

// The local player took the output from a sender (aka_ap_wrap.c): it wins.
static void on_local_play(void)
{
    give_volume_back(); // what the sender set was not meant for this file
    if (!state.session || !local_has_it()) {
        return;
    }
    set_streaming(false);
    aka_ap_session_yield(now_ms());
    if (!state.paused && dacp_can_send()) {
        dacp_send_playpause();
    }
}

// Silence on the player only, for a sender that cannot be told to pause.
static void mute(bool on)
{
    aka_ap_output_hold(AKA_AP_HOLD_USER, on);
    cancel_rise();
    aka_ap_session_state(on || state.paused ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING, true,
                         now_ms());
    ESP_LOGI(TAG, "%s on the player only", on ? "paused" : "resumed");
}

// The player's play/pause key. A mute ends first: the sender may have become
// reachable since.
static void on_play_pause(void)
{
    const bool muted = (aka_ap_output_holds() & AKA_AP_HOLD_USER) != 0;
    if (muted) {
        mute(false);
        if (!state.paused) {
            return; // the sender has been playing all along
        }
    }
    if (dacp_can_send()) {
        dacp_send_playpause();
    } else if (!muted) {
        mute(true);
    }
}

static void skip(bool forward)
{
    if (!dacp_can_send()) {
        ESP_LOGW(TAG, "this sender takes no remote commands");
    } else if (forward) {
        dacp_send_next();
    } else {
        dacp_send_prev();
    }
}

// The sender's slider. It may turn the player up only while it is what sounds:
// not before it plays, paused or muted, and not at all while the local player
// has the output.
static void on_sender_volume(int percent)
{
    const int now = aka_dsp_volume();
    if (local_has_it()) {
        return;
    }
    const bool sounds = state.session && !state.paused && aka_ap_output_holds() == 0;
    if (!sounds && percent >= now) {
        return;
    }
    state.volume = aka_ap_volume_request(state.volume, percent, now, now_ms());
}

// A setting that was read once is answered from memory.
static void read_settings(void)
{
    int32_t high = 0;
    if (aka_settings_get_int("airplay_48k", &high) == ESP_OK) {
        aka_ap_output_set_48k(high != 0);
    }
}

static void handle(const aka_ap_msg_t *msg)
{
    switch (msg->type) {
    case AKA_AP_MSG_WIFI_UP:
        network_up();
        break;
    case AKA_AP_MSG_WIFI_DOWN:
        network_down();
        break;
    case AKA_AP_MSG_LOCAL_PLAY:
        on_local_play();
        break;
    case AKA_AP_MSG_SENDER:
        guard_volume();
        break;
    case AKA_AP_MSG_VOLUME:
        on_sender_volume(msg->value);
        break;
    case AKA_AP_MSG_USER_VOLUME:
        state.volume = aka_ap_volume_set_by_user(state.volume, msg->value);
        aka_ap_wrap_volume(msg->value, msg->value);
        if (dacp_can_send()) {
            dacp_send_volume((float)msg->value);
        }
        break;
    case AKA_AP_MSG_PLAYING:
        on_playing();
        break;
    case AKA_AP_MSG_PAUSED:
        on_paused();
        break;
    case AKA_AP_MSG_DISCONNECTED:
        on_disconnected();
        break;
    case AKA_AP_MSG_METADATA:
        aka_ap_session_metadata(&msg->meta, now_ms());
        break;
    case AKA_AP_MSG_COVER:
        aka_ap_session_cover(msg->cover, now_ms());
        break;
    case AKA_AP_MSG_PLAY_PAUSE:
        on_play_pause();
        break;
    case AKA_AP_MSG_NEXT:
        skip(true);
        break;
    case AKA_AP_MSG_PREV:
        skip(false);
        break;
    case AKA_AP_MSG_SETTINGS:
        read_settings();
        break;
    default:
        break;
    }
}

// ---------------- Bluetooth ----------------
// With Bluetooth on, a stream left 12 KB of internal RAM free, the largest block
// under 9 KB; without it, 37 KB. The mode manager's check before the start cannot
// tell the two apart, as what is free then also depends on whether Wi-Fi is up.

static void say_bluetooth_is_why(void)
{
    ESP_LOGE(TAG, "turn Bluetooth off first: not enough memory for both");
    // Stays until a key is pressed; a "no memory" toast lies over it for its
    // short time. Three lines of 13 characters: this takes two.
    (void)aka_ui_popup("AirPlay needs Bluetooth off", NULL, NULL);
}

// Turned on in this mode, which aka_ble allows while no stream runs. Its state,
// not its setting: the console can set that and have the start refused.
static void leave_for_bluetooth(void)
{
#ifdef CONFIG_AKA_BLE
    if (!state.leaving && aka_ble_state() != AKA_BLE_OFF
        && aka_mode_request(AKA_MODE_LOCAL) == ESP_OK) {
        state.leaving = true;
        say_bluetooth_is_why();
    }
#endif
}

// What happens without a message.
static void tick(void)
{
    const uint32_t now = now_ms();
    aka_ap_tasks_reap();
    int volume = -1;
    state.volume = aka_ap_volume_step(state.volume, aka_dsp_volume(), now, &volume);
    if (volume >= 0) {
        aka_ap_wrap_volume(volume, state.volume.user);
        const esp_err_t err = aka_dsp_set_volume(volume);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "volume rc=%s", esp_err_to_name(err));
        }
    }
    // What is there now may be less than asked for, or set on the player.
    state.volume = aka_ap_volume_observe(state.volume, aka_dsp_volume());
    aka_ap_wrap_volume(aka_dsp_volume(), state.volume.user);
    if (state.session && now - state.position_ms >= POSITION_MS) {
        state.position_ms = now;
        aka_ap_session_tick(now);
    }
    if (state.session && state.streaming && now - state.stats_ms >= STATS_MS) {
        print_stats();
    }
    leave_for_bluetooth();
}

// ---------------- start and stop ----------------

typedef struct {
    SemaphoreHandle_t done;
    esp_err_t err;
} nvs_call_t;

// Internal stack: the only flash access of aka_airplay.
static void nvs_task(void *arg)
{
    nvs_call_t *call = arg;
    char name[AKA_AP_DEVICE_NAME_MAX + 1] = DEFAULT_NAME;
    (void)aka_settings_get_str("device_name", name, sizeof(name));
    aka_ap_glue_set_name(name);
    read_settings();
    call->err = hap_init(); // the pairing keys
    ESP_LOGI(TAG, "keys stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    xSemaphoreGive(call->done);
    vTaskDelete(NULL);
}

static esp_err_t load_stored(void)
{
    static StaticSemaphore_t storage;
    static nvs_call_t call;
    call.done = xSemaphoreCreateBinaryStatic(&storage);
    if (xTaskCreate(nvs_task, "ap_nvs", NVS_STACK_BYTES, &call, PRIORITY, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(call.done, portMAX_DELAY);
    return call.err;
}

static esp_err_t start(void)
{
    state = (typeof(state)){0};
    (void)aka_player_stop();
    state.volume = aka_ap_volume_start(aka_dsp_volume());
    esp_err_t err = load_stored();
    if (err == ESP_OK) {
        err = audio_receiver_init();
    }
    if (err == ESP_OK) {
        err = aka_ap_output_start();
    }
    if (err != ESP_OK) {
        return err;
    }
    dacp_init();
    err = aka_ap_session_register();
    if (err == ESP_OK) {
        err = listen(AKA_EVENT_WIFI_UP, &state.on_wifi_up);
    }
    if (err == ESP_OK) {
        err = listen(AKA_EVENT_WIFI_DOWN, &state.on_wifi_down);
    }
    if (err == ESP_OK) {
        err = listen(AKA_EVENT_SETTING_CHANGED, &state.on_setting);
    }
    if (err == ESP_OK) {
        err = aka_wifi_acquire(WIFI_REASON);
    }
    return err;
}

// Waits for upstream's tasks to end, freeing them as they do.
static bool ended(unsigned (*alive)(void), int wait_ms)
{
    for (int waited = 0; waited < wait_ms; waited += TICK_MS) {
        aka_ap_tasks_reap();
        if (alive() == 0) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
    }
    aka_ap_tasks_reap();
    return alive() == 0;
}

// Also after a start that failed half way.
static void stop(void)
{
    unlisten_all();
    aka_ap_output_stop(); // first: silence
    unadvertise();
    if (state.server) {
        rtsp_server_stop();
        rtsp_stop_event_port_task();
        state.server = false;
    }
    // A client task still uses the receiver, the clocks and DACP while it ends.
    if (ended(aka_ap_rtsp_tasks_alive, RTSP_END_MS)) {
        audio_receiver_stop();
        ptp_clock_stop();
        ntp_clock_stop();
        dacp_deinit();
        if (ended(aka_ap_tasks_alive, TASKS_END_MS)) {
            audio_receiver_deinit();
        } else {
            ESP_LOGE(TAG, "%u tasks left, keeping the buffers", aka_ap_tasks_alive());
        }
    } else {
        ESP_LOGE(TAG, "the server did not end, keeping the buffers");
    }
    set_streaming(false);
    state.session = false;
    aka_ap_session_unregister();
    give_volume_back();
    (void)aka_wifi_release(WIFI_REASON);
}

static void control_task(void *arg)
{
    (void)arg;
    start_result = start();
    if (start_result == ESP_OK) {
        atomic_store(&accepting, true);
        if (aka_wifi_is_up()) {
            const aka_ap_msg_t up = {.type = AKA_AP_MSG_WIFI_UP};
            aka_ap_ctrl_post(&up);
        }
        xSemaphoreGive(answered);
        static aka_ap_msg_t msg; // this task's; spares its stack
        for (;;) {
            if (xQueueReceive(queue, &msg, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
                if (msg.type == AKA_AP_MSG_STOP) {
                    break;
                }
                handle(&msg);
            }
            tick();
        }
        atomic_store(&accepting, false);
    }
    stop();
    xQueueReset(queue);
    ESP_LOGI(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    xSemaphoreGive(answered);
    vTaskSuspend(NULL); // whoever waited for the answer deletes it
}

static void delete_control_task(void)
{
    vTaskDeleteWithCaps(task);
    task = NULL;
}

esp_err_t aka_ap_ctrl_start(void)
{
#ifdef CONFIG_AKA_BLE
    if (aka_ble_enabled()) {
        say_bluetooth_is_why();
        return ESP_ERR_NO_MEM;
    }
#endif
    if (queue == NULL) {
        queue = xQueueCreateWithCaps(QUEUE_LENGTH, sizeof(aka_ap_msg_t),
                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        answered = xSemaphoreCreateBinary();
    }
    if (queue == NULL || answered == NULL
        || xTaskCreateWithCaps(control_task, "airplay", STACK_BYTES, NULL, PRIORITY, &task,
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreTake(answered, portMAX_DELAY);
    const esp_err_t err = start_result;
    if (err != ESP_OK) {
        delete_control_task(); // it has taken everything down
    }
    return err;
}

esp_err_t aka_ap_ctrl_stop(void)
{
    if (task == NULL) {
        return ESP_OK;
    }
    const aka_ap_msg_t msg = {.type = AKA_AP_MSG_STOP};
    if (xQueueSend(queue, &msg, portMAX_DELAY) != pdTRUE) {
        return ESP_FAIL;
    }
    xSemaphoreTake(answered, portMAX_DELAY);
    delete_control_task();
    return ESP_OK;
}
