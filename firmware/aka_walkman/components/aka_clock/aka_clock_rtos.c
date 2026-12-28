// The clock task and what it hangs on: the settings, the events, light sleep,
// the display, Wi-Fi, power-off and the public calls.
//
// The task is ticked by an esp_timer, not by a FreeRTOS delay: in light sleep
// the tick count stands still, esp_timer does not, and aka_pm wakes the chip
// often enough for it. Its stack is in PSRAM, so it never writes a setting.
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "aka_clock_priv.h"
#include "aka_clock_state.h"
#include "aka_events.h"
#include "aka_module.h"
#include "aka_power.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#if CONFIG_AKA_WIFI
#include "aka_wifi.h"
#endif

#if CONFIG_AKA_PM_DRYRUN
#define POWER_OFF_DRY true
#else
#define POWER_OFF_DRY false
#endif

#define TAG AKA_CLOCK_TAG_ALARM
// Core 0, above aka_pm's task: an alarm has to hold the chip awake before
// that one puts it to sleep again.
#define TASK_PRIORITY 5
#define TASK_CORE 0
#define TASK_STACK_BYTES (6 * 1024) // the card, and the player's calls
#define TICK_US (500 * 1000)
#define QUEUE_LENGTH 16
#define MODULE_PRIORITY 320 // after the settings, the player and the UI
#define US_PER_MS 1000
#define WIFI_REASON "alarm"
#define LOCK_NAME "alarm" // as `pm status` shows it
#define TZ_MAX 63
#define TZ_DEFAULT "UTC0"
#define SETTINGS_ROW_ORDER 210

AKA_SETTING(alarm1, STRING, "", 0, AKA_CLOCK_RECORD_MAX - 1, 0);
AKA_SETTING(alarm2, STRING, "", 0, AKA_CLOCK_RECORD_MAX - 1, 0);
AKA_SETTING(alarm3, STRING, "", 0, AKA_CLOCK_RECORD_MAX - 1, 0);
AKA_SETTING(tz, STRING, TZ_DEFAULT, 1, TZ_MAX, 0);
AKA_SETTING(sleep_pwroff, BOOL, 0, 0, 1, 0); // the sleep timer switches off
AKA_SETTING_ITEM(sleep_pwroff, "Sleep power off", SETTINGS_ROW_ORDER);

static const char *const ALARM_KEYS[AKA_CLOCK_ALARMS] = {"alarm1", "alarm2", "alarm3"};

typedef enum { MSG_TICK, MSG_KEY, MSG_SYNCED, MSG_TRACK, MSG_CHANGED } msg_type_t;

typedef struct {
    msg_type_t type;
    aka_event_key_t key;
} msg_t;

static StaticSemaphore_t engine_memory;
static SemaphoreHandle_t engine; // around every call of the core
static StaticQueue_t queue_memory;
static uint8_t queue_items[QUEUE_LENGTH * sizeof(msg_t)];
static QueueHandle_t queue;
static esp_pm_lock_handle_t awake_lock;
static bool awake; // the engine lock's
static atomic_bool waiting; // aka_pm must treat the user as expected
static void (*_Atomic listener)(void);

static portMUX_TYPE shown_mux = portMUX_INITIALIZER_UNLOCKED;
static aka_clock_status_t shown; // behind shown_mux

static bool publish(void);

// ---------------- what the engine asks for ----------------

uint64_t aka_clock_port_now_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / US_PER_MS);
}

time_t aka_clock_port_time(void)
{
    return time(NULL);
}

bool aka_clock_port_alarm(size_t index, aka_clock_alarm_t *out)
{
    char record[AKA_CLOCK_RECORD_MAX];
    return index < AKA_CLOCK_ALARMS &&
           aka_settings_get_str(ALARM_KEYS[index], record, sizeof(record)) == ESP_OK &&
           aka_clock_decode(record, out);
}

bool aka_clock_port_sleep_power_off(void)
{
    int32_t value = 0;
    return aka_settings_get_int("sleep_pwroff", &value) == ESP_OK && value != 0;
}

void aka_clock_port_hold_awake(bool on)
{
    if (on == awake || awake_lock == NULL) {
        return;
    }
    awake = on;
    const esp_err_t err = on ? esp_pm_lock_acquire(awake_lock) : esp_pm_lock_release(awake_lock);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "pm lock rc=%s", esp_err_to_name(err));
    }
}

void aka_clock_port_wifi(bool on)
{
#if CONFIG_AKA_WIFI
    const esp_err_t err = on ? aka_wifi_acquire(WIFI_REASON) : aka_wifi_release(WIFI_REASON);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "wifi rc=%s", esp_err_to_name(err));
    }
#else
    (void)on;
#endif
}

void aka_clock_port_toast(const char *text)
{
    const esp_err_t err = aka_ui_toast(text);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
    }
}

void aka_clock_port_show_ring(bool on)
{
    if (!on) {
        return; // the screen leaves by itself: it listens
    }
    atomic_store(&waiting, true); // lights the display, see the wrap below
    publish(); // before the screen asks
    const esp_err_t err = aka_ui_show("ringing");
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "screen rc=%s", esp_err_to_name(err));
    }
}

// On external power the cut does nothing and would leave the player half shut
// down.
void aka_clock_port_power_off(void)
{
    const aka_charge_state_t charge = aka_power_status().state;
    if (!POWER_OFF_DRY && (charge == AKA_CHARGE_CHARGING || charge == AKA_CHARGE_FULL)) {
        ESP_LOGI(AKA_CLOCK_TAG_SLEEP, "on external power, staying on");
        aka_clock_port_toast("On USB, staying on");
        return;
    }
    ESP_LOGI(AKA_CLOCK_TAG_SLEEP, "power off%s", POWER_OFF_DRY ? " (dry)" : "");
    const esp_err_t err = aka_power_off(POWER_OFF_DRY);
    if (err != ESP_OK) {
        ESP_LOGE(AKA_CLOCK_TAG_SLEEP, "power off rc=%s", esp_err_to_name(err));
    }
}

// An alarm is something that waits for the user: aka_pm keeps the display lit.
// The linker sends aka_pm's question through here (CMakeLists.txt).
bool __real_aka_pm_waiting_for_user(void);
bool __wrap_aka_pm_waiting_for_user(void);

bool __wrap_aka_pm_waiting_for_user(void)
{
    return atomic_load(&waiting) || __real_aka_pm_waiting_for_user();
}

// ---------------- the lock and what is shown ----------------

static void lock(void)
{
    xSemaphoreTake(engine, portMAX_DELAY);
}

static bool differs(const aka_clock_status_t *a, const aka_clock_status_t *b)
{
    return a->ring != b->ring || a->sleep != b->sleep || a->time_set != b->time_set ||
           a->syncing != b->syncing || a->next_alarm != b->next_alarm ||
           a->snooze_left_s != b->snooze_left_s ||
           (a->sleep_left_s + 59) / 60 != (b->sleep_left_s + 59) / 60;
}

// The engine lock held. Returns whether something of it has changed.
static bool publish(void)
{
    const aka_clock_status_t now = aka_clock_core_status();
    portENTER_CRITICAL(&shown_mux);
    const bool changed = differs(&shown, &now);
    shown = now;
    portEXIT_CRITICAL(&shown_mux);
    return changed;
}

// A ringing alarm, and a snoozed one that auto-off would not let come back.
static bool alarm_waits(void)
{
    if (aka_clock_core_ringing()) {
        return true;
    }
    int32_t auto_off_min = 0;
    return aka_clock_core_status().ring == AKA_CLOCK_RING_SNOOZED &&
           aka_settings_get_int("autooff", &auto_off_min) == ESP_OK && auto_off_min > 0 &&
           auto_off_min <= AKA_CLOCK_SNOOZE_MIN;
}

// Publishes the status, lets go of the engine and tells the listener.
static void unlock(void)
{
    atomic_store(&waiting, alarm_waits());
    const bool changed = publish();
    xSemaphoreGive(engine);
    void (*fn)(void) = atomic_load(&listener);
    if (changed && fn != NULL) {
        fn();
    }
}

// ---------------- the task ----------------

static void send(const msg_t *msg)
{
    if (xQueueSend(queue, msg, 0) != pdTRUE && msg->type != MSG_TICK) {
        ESP_LOGW(TAG, "event lost type=%d", (int)msg->type);
    }
}

static void on_timer(void *arg)
{
    (void)arg;
    const msg_t msg = {.type = MSG_TICK};
    send(&msg);
}

static void apply_time_zone(void)
{
    char zone[TZ_MAX + 1];
    if (aka_settings_get_str("tz", zone, sizeof(zone)) != ESP_OK) {
        strcpy(zone, TZ_DEFAULT);
    }
    if (setenv("TZ", zone, 1) != 0) {
        ESP_LOGW(TAG, "time zone not set");
    }
    tzset();
}

static bool is_ours(const char *key)
{
    return strcmp(key, "tz") == 0 || strncmp(key, "alarm", 5) == 0;
}

// Runs in the event loop task: it only passes things on.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    msg_t msg = {.type = MSG_TICK};
    switch (id) {
    case AKA_EVENT_KEY:
    case AKA_EVENT_LOCKED_KEY:
        msg = (msg_t){.type = MSG_KEY, .key = *(const aka_event_key_t *)data};
        break;
    case AKA_EVENT_TIME_SYNCED:
        msg.type = MSG_SYNCED;
        break;
    case AKA_EVENT_PLAY_TRACK_CHANGED:
        msg.type = MSG_TRACK;
        break;
    case AKA_EVENT_SETTING_CHANGED:
        if (!is_ours(((const aka_event_setting_t *)data)->key)) {
            return;
        }
        msg.type = MSG_CHANGED;
        break;
    default:
        return;
    }
    send(&msg);
}

static void handle(const msg_t *msg)
{
    switch (msg->type) {
    case MSG_KEY:
        aka_clock_core_key(&msg->key);
        break;
    case MSG_SYNCED:
        aka_clock_core_synced();
        break;
    case MSG_TRACK:
        aka_clock_core_track_changed();
        break;
    case MSG_CHANGED:
        apply_time_zone();
        aka_clock_core_changed();
        break;
    case MSG_TICK:
        break;
    }
    aka_clock_core_tick();
}

static void clock_task(void *arg)
{
    (void)arg;
    for (;;) {
        msg_t msg;
        if (xQueueReceive(queue, &msg, portMAX_DELAY) == pdTRUE) {
            lock();
            handle(&msg);
            unlock();
        }
    }
}

// ---------------- the public calls ----------------

aka_clock_status_t aka_clock_status(void)
{
    portENTER_CRITICAL(&shown_mux);
    const aka_clock_status_t status = shown;
    portEXIT_CRITICAL(&shown_mux);
    return status;
}

void aka_clock_set_listener(void (*fn)(void))
{
    atomic_store(&listener, fn);
}

esp_err_t aka_clock_alarm_get(size_t index, aka_clock_alarm_t *out)
{
    if (index >= AKA_CLOCK_ALARMS || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!aka_clock_port_alarm(index, out)) {
        *out = (aka_clock_alarm_t){0};
    }
    return ESP_OK;
}

esp_err_t aka_clock_alarm_set(size_t index, const aka_clock_alarm_t *alarm)
{
    if (index >= AKA_CLOCK_ALARMS || alarm == NULL || engine == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (alarm->used &&
        (alarm->hour > 23 || alarm->minute > 59 || (alarm->days & AKA_CLOCK_ALL_DAYS) == 0 ||
         alarm->volume < 1 || alarm->volume > 100 || !aka_clock_source_valid(alarm->source))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (alarm->used && alarm->on && !aka_clock_time_set(time(NULL))) {
        lock();
        aka_clock_core_request_sync(); // so that a later try may work
        unlock();
        return ESP_ERR_INVALID_STATE;
    }
    char record[AKA_CLOCK_RECORD_MAX];
    if (!aka_clock_encode(alarm, record, sizeof(record))) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_err_t err = aka_settings_set_str(ALARM_KEYS[index], record);
    lock();
    aka_clock_core_changed(); // the clock task does the rest at its next tick
    unlock();
    return err;
}

esp_err_t aka_clock_sleep_minutes(uint32_t minutes)
{
    if (engine == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    lock();
    const esp_err_t err = aka_clock_core_sleep_minutes(minutes);
    unlock();
    return err;
}

esp_err_t aka_clock_sleep_track(void)
{
    if (engine == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    lock();
    const esp_err_t err = aka_clock_core_sleep_track();
    unlock();
    return err;
}

static void with_engine(void (*call)(void))
{
    if (engine != NULL) {
        lock();
        call();
        unlock();
    }
}

void aka_clock_sleep_cancel(void)
{
    with_engine(aka_clock_core_sleep_cancel);
}

void aka_clock_snooze(void)
{
    with_engine(aka_clock_core_snooze);
}

void aka_clock_stop(void)
{
    with_engine(aka_clock_core_stop);
}

void aka_clock_sleep_line(char *out, size_t size)
{
    if (engine == NULL) {
        snprintf(out, size, "sleep: off");
        return;
    }
    lock();
    aka_clock_core_sleep_line(out, size);
    unlock();
}

// ---------------- boot ----------------

static esp_err_t start_events(void)
{
    static const int32_t IDS[] = {AKA_EVENT_KEY, AKA_EVENT_LOCKED_KEY, AKA_EVENT_TIME_SYNCED,
                                  AKA_EVENT_PLAY_TRACK_CHANGED, AKA_EVENT_SETTING_CHANGED};
    esp_err_t err = ESP_OK;
    for (size_t i = 0; err == ESP_OK && i < sizeof(IDS) / sizeof(IDS[0]); i++) {
        err = esp_event_handler_register(AKA_EVENT, IDS[i], on_event, NULL);
    }
    return err;
}

static esp_err_t clock_init(void)
{
    engine = xSemaphoreCreateMutexStatic(&engine_memory);
    queue = xQueueCreateStatic(QUEUE_LENGTH, sizeof(msg_t), queue_items, &queue_memory);
    // Without it an alarm in light sleep would stop again: said, and carried on.
    esp_err_t err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, LOCK_NAME, &awake_lock);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pm lock rc=%s", esp_err_to_name(err));
    }
    apply_time_zone();
    aka_clock_core_reset();
    if (xTaskCreatePinnedToCoreWithCaps(clock_task, "clock", TASK_STACK_BYTES, NULL,
                                        TASK_PRIORITY, NULL, TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    const esp_timer_create_args_t args = {
        .callback = on_timer, .name = "clock", .skip_unhandled_events = true};
    esp_timer_handle_t timer = NULL;
    err = esp_timer_create(&args, &timer);
    if (err == ESP_OK) {
        err = esp_timer_start_periodic(timer, TICK_US);
    }
    return err == ESP_OK ? start_events() : err;
}

AKA_MODULE(clock, clock_init, MODULE_PRIORITY);
