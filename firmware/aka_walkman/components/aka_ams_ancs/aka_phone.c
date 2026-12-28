// The module: the settings, the session "PHONE" with its keys, and the timer of
// the notice.
#include <stdlib.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_module.h"
#include "aka_phone_alert.h"
#include "aka_phone_priv.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define MODULE_PRIORITY 320 // after the UI, the player and Bluetooth
#define VOLUME_STEPS_MAX 4  // of one knob event
#define US_PER_MS 1000u

static const char *TAG = "ams";

AKA_SETTING(ams, BOOL, 1, 0, 1, 0);
AKA_SETTING(ntf_calls, BOOL, 1, 0, 1, 0);
AKA_SETTING(ntf_msgs, BOOL, 1, 0, 1, 0);
AKA_SETTING(ntf_mail, BOOL, 0, 0, 1, 0);
AKA_SETTING(ntf_other, BOOL, 0, 0, 1, 0);
AKA_SETTING_ITEM(ntf_calls, "Call alert", 120);
AKA_SETTING_ITEM(ntf_msgs, "Msg alert", 130);
AKA_SETTING_ITEM(ntf_mail, "Mail alert", 140);
AKA_SETTING_ITEM(ntf_other, "Other alert", 150);

static aka_session_t *session; // made at boot and kept
static esp_timer_handle_t alert_timer;
static portMUX_TYPE alert_lock = portMUX_INITIALIZER_UNLOCKED;

// ---------------- the session ----------------

static esp_err_t phone_play_pause(void *ctx)
{
    (void)ctx;
    return aka_phone_link_command(AKA_AMS_CMD_TOGGLE, 1);
}

static esp_err_t phone_next(void *ctx)
{
    (void)ctx;
    return aka_phone_link_command(AKA_AMS_CMD_NEXT, 1);
}

static esp_err_t phone_prev(void *ctx)
{
    (void)ctx;
    return aka_phone_link_command(AKA_AMS_CMD_PREV, 1);
}

// The iPhone takes steps, not a level: the screen asks for the player's volume
// plus what the knob was turned, and that difference is what the phone gets.
// The player's own volume stays as it is.
static esp_err_t phone_set_volume(void *ctx, int percent)
{
    (void)ctx;
    const int steps = percent - aka_dsp_volume();
    if (steps == 0) {
        return ESP_OK;
    }
    const int count = abs(steps) < VOLUME_STEPS_MAX ? abs(steps) : VOLUME_STEPS_MAX;
    return aka_phone_link_command(steps > 0 ? AKA_AMS_CMD_VOLUME_UP : AKA_AMS_CMD_VOLUME_DOWN,
                                  count);
}

static const aka_session_ops_t OPS = {.play_pause = phone_play_pause,
                                      .next = phone_next,
                                      .prev = phone_prev,
                                      .set_volume = phone_set_volume};

void aka_phone_publish(const aka_session_info_t *info)
{
    const esp_err_t err = aka_session_publish(session, info);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "publish rc=%s", esp_err_to_name(err));
    }
}

esp_err_t aka_phone_show(void)
{
    // Its keys go to the phone from now on, so the player must not go on.
    const esp_err_t paused = aka_player_pause();
    if (paused != ESP_OK && paused != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(paused));
    }
    return aka_session_activate(session);
}

// Only from the phone: another source that is active stays.
static void back_to_the_player(void)
{
    aka_session_info_t *info = malloc(sizeof(*info)); // too large for a stack
    const bool phones = info == NULL || aka_session_info(info) != ESP_OK
                        || strcmp(info->source, AKA_AMS_SOURCE) == 0;
    free(info);
    if (!phones) {
        return;
    }
    const esp_err_t err = aka_session_activate(NULL);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "local session rc=%s", esp_err_to_name(err));
    }
}

// ---------------- the switch ----------------

bool aka_phone_enabled(void)
{
    int32_t on = 0;
    return aka_settings_get_int(AKA_PHONE_SETTING, &on) == ESP_OK && on != 0;
}

esp_err_t aka_phone_enable(bool on)
{
    const esp_err_t err = aka_settings_set_int(AKA_PHONE_SETTING, on ? 1 : 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "setting not saved rc=%s", esp_err_to_name(err));
    }
    if (!on) {
        back_to_the_player();
    }
    aka_phone_link_apply(true);
    return err;
}

// ---------------- events (the event loop task) ----------------

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == AKA_EVENT_PLAY_STARTED) {
        back_to_the_player(); // a local file was started: the keys are its
    } else if (id == AKA_EVENT_SOURCE_SELECT) {
        const aka_event_source_select_t *selected = data;
        if (strcmp(selected->mode, "local") == 0) {
            back_to_the_player();
        }
    } else if (id == AKA_EVENT_SETTING_CHANGED) {
        const aka_event_setting_t *changed = data;
        if (strcmp(changed->key, AKA_PHONE_SETTING) == 0) {
            if (!aka_phone_enabled()) {
                back_to_the_player();
            }
            aka_phone_link_apply(false); // changed with `set` on the console
        }
    }
}

// The linker hooks (CMakeLists.txt) hang on how aka_ble is written. If it
// changes, the build still works, so say it here.
static void on_bluetooth(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    if (aka_ble_state() != AKA_BLE_OFF && !aka_phone_link_hooked()) {
        ESP_LOGE(TAG, "not hooked into the Bluetooth host: no media keys, no notices");
    }
}

// ---------------- the notice's port ----------------

void aka_phone_alert_port_lock(void)
{
    taskENTER_CRITICAL(&alert_lock);
}

void aka_phone_alert_port_unlock(void)
{
    taskEXIT_CRITICAL(&alert_lock);
}

void *aka_phone_alert_port_alloc(size_t size)
{
    return heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void on_alert_time(void *arg)
{
    (void)arg;
    aka_phone_alert_expired();
}

void aka_phone_alert_port_start(unsigned ms)
{
    (void)esp_timer_stop(alert_timer); // fails if it does not run
    const esp_err_t err = esp_timer_start_once(alert_timer, (uint64_t)ms * US_PER_MS);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "notice timer rc=%s", esp_err_to_name(err));
    }
}

// ---------------- the module ----------------

static esp_err_t phone_init(void)
{
    static const int32_t EVENTS[] = {AKA_EVENT_PLAY_STARTED, AKA_EVENT_SOURCE_SELECT,
                                     AKA_EVENT_SETTING_CHANGED};
    const esp_timer_create_args_t timer = {.callback = on_alert_time, .name = "phone_alert"};
    esp_err_t err = esp_timer_create(&timer, &alert_timer);
    if (err == ESP_OK) {
        err = aka_session_register(AKA_AMS_SOURCE, &OPS, &session);
    }
    for (size_t i = 0; err == ESP_OK && i < sizeof(EVENTS) / sizeof(EVENTS[0]); i++) {
        err = esp_event_handler_register(AKA_EVENT, EVENTS[i], on_event, NULL);
    }
    if (err == ESP_OK) {
        err = esp_event_handler_register(AKA_BLE_EVENT, AKA_BLE_EVENT_STATE, on_bluetooth, NULL);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (!aka_phone_console_hooked()) {
        ESP_LOGE(TAG, "there is no `ble` command: `ble ams` is missing");
    }
    // Too large for this task's stack.
    aka_session_info_t *idle = heap_caps_malloc(sizeof(*idle), MALLOC_CAP_SPIRAM);
    if (idle == NULL) {
        return ESP_ERR_NO_MEM;
    }
    aka_ams_session_info(NULL, 0, idle);
    aka_phone_publish(idle);
    heap_caps_free(idle);
    return aka_phone_link_init();
}

AKA_MODULE(aka_ams_ancs, phone_init, MODULE_PRIORITY);
