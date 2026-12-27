// The headphones task, what wakes it, and the modules.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "../aka_settings/aka_settings_priv.h" // aka_settings_record_int
#include "aka_events.h"
#include "aka_hp_commands.h"
#include "aka_hp_port.h"
#include "aka_hp_port_idf.h"
#include "aka_hp_sound.h"
#include "aka_hp_standby.h"
#include "aka_hp_task.h"
#include "aka_hp_wake.h"
#include "aka_module.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

// After aka_settings has put the saved gain and volume back (225) and before
// anything can play: the gain is low until a measurement.
#define SAFE_PRIORITY 226
// The task starts after the resume of ticket 025 (850), whose silent loading
// must not be taken for playback, and before the console.
#define TASK_MODULE_PRIORITY 860
// Parses files and writes settings.
#define TASK_STACK_BYTES 6144
#define TASK_PRIORITY 3
#define TASK_CORE 0
#define US_PER_MS 1000
// A wake that takes longer goes on at low gain. A measurement takes about 2.5 s.
#define WAKE_WAIT_MS 8000
// Two polls and some: an older look at the jack says nothing about it.
#define POLL_FRESH_MS (2 * AKA_HP_POLL_MS + 100)

static const char *TAG = "hp";

static TaskHandle_t task;
static SemaphoreHandle_t wake;
static SemaphoreHandle_t done;
static SemaphoreHandle_t callers; // one command at a time
static SemaphoreHandle_t wakers;  // one wake at a time
static SemaphoreHandle_t woken;
static portMUX_TYPE shared = portMUX_INITIALIZER_UNLOCKED;

static struct {
    aka_hp_cmd_t cmd;
    char arg[AKA_HP_ARG_BYTES];
    char why[64];
    esp_err_t result;
} request;
static atomic_bool request_waiting;
static atomic_bool import_wanted;
static aka_hp_import_state_t import_state; // guarded by `shared`
static atomic_bool gain_changed;
static atomic_bool auto_changed;
static atomic_int own_gain_events; // of show_gain(), not the user's

// Where the wake that a caller waits for stands.
enum { WAKE_NONE, WAKE_ASKED, WAKE_AT_WORK, WAKE_ABANDONED };
static atomic_int wake_step;
static atomic_bool wake_held;   // a caller is between _begin() and _end()
static atomic_bool wake_missed; // somebody went on without a decision
static atomic_bool wake_same_plug;
static atomic_uint polled_ms; // of the last poll

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

esp_err_t aka_hp_task_call(aka_hp_cmd_t cmd, const char *arg, char *why, size_t why_size)
{
    why[0] = '\0';
    if (task == NULL || xTaskGetCurrentTaskHandle() == task) {
        return ESP_ERR_INVALID_STATE;
    }
    if (arg != NULL && strlen(arg) >= sizeof(request.arg)) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(callers, portMAX_DELAY);
    request.cmd = cmd;
    snprintf(request.arg, sizeof(request.arg), "%s", arg != NULL ? arg : "");
    request.why[0] = '\0';
    atomic_store(&request_waiting, true);
    xSemaphoreGive(wake);
    xSemaphoreTake(done, portMAX_DELAY);
    const esp_err_t result = request.result;
    snprintf(why, why_size, "%s", request.why);
    xSemaphoreGive(callers);
    return result;
}

bool aka_hp_task_wake_busy(void)
{
    return atomic_load(&wake_held);
}

bool aka_hp_task_waking(void)
{
    const int step = atomic_load(&wake_step);
    return atomic_load(&wake_held) || step == WAKE_AT_WORK || step == WAKE_ABANDONED;
}

bool aka_hp_task_wake_abandoned(void)
{
    return atomic_load(&wake_step) == WAKE_ABANDONED;
}

bool aka_hp_task_take_missed(void)
{
    return atomic_exchange(&wake_missed, false);
}

bool aka_hp_task_missed_pending(void)
{
    return atomic_load(&wake_missed);
}

bool aka_hp_task_polled_lately(void)
{
    return now_ms() - atomic_load(&polled_ms) <= POLL_FRESH_MS;
}

bool aka_hp_task_wake_begin(void)
{
    // The task never waits for itself.
    if (task == NULL || xTaskGetCurrentTaskHandle() == task) {
        return false;
    }
    xSemaphoreTake(wakers, portMAX_DELAY);
    atomic_store(&wake_held, true);
    return true;
}

void aka_hp_task_wake_end(void)
{
    atomic_store(&wake_held, false);
    xSemaphoreGive(wakers);
}

// Nobody decided: the quietest that is sure.
static void wake_unaided(bool same_plug)
{
    ESP_LOGW(TAG, "wake: not checked, gain low");
    atomic_store(&wake_missed, true); // first: from here on nothing may raise
    (void)aka_hp_port_set_gain(AKA_CS43131_GAIN_LOW); // logged by the driver
    const int safe = aka_hp_port_start_volume();
    if (!same_plug) { // written even if low enough: see volume_down()
        const int volume = aka_hp_port_volume();
        const esp_err_t err = aka_hp_port_set_volume(volume < safe ? volume : safe);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "volume not lowered rc=%s", esp_err_to_name(err));
        }
    }
}

void aka_hp_task_wake(bool same_plug)
{
    if (task == NULL || xTaskGetCurrentTaskHandle() == task) {
        wake_unaided(same_plug);
        return;
    }
    (void)xSemaphoreTake(woken, 0); // of a wake that was given up on
    atomic_store(&wake_same_plug, same_plug);
    atomic_store(&wake_step, WAKE_ASKED);
    xSemaphoreGive(wake);
    if (xSemaphoreTake(woken, pdMS_TO_TICKS(WAKE_WAIT_MS)) == pdTRUE) {
        return;
    }
    int step = WAKE_ASKED;
    if (!atomic_compare_exchange_strong(&wake_step, &step, WAKE_NONE)) {
        step = WAKE_AT_WORK;
        if (!atomic_compare_exchange_strong(&wake_step, &step, WAKE_ABANDONED)) {
            return; // done just now
        }
    }
    wake_unaided(same_plug);
}

// What a standby may take on trust about the plug.
static void publish_plug(const aka_hp_logic_t *hp)
{
    aka_hp_standby_plugged(hp->state == AKA_HP_IN && !hp->recheck && !hp->unchecked &&
                           !hp->unproven);
}

// The jack has just been looked at. What was found first, then how old it is:
// a power-down in between must not take old news for new.
static void looked(const aka_hp_logic_t *hp)
{
    publish_plug(hp);
    atomic_store(&polled_ms, now_ms());
}

static void serve_wake(aka_hp_logic_t *hp)
{
    // An earlier wake that was given up on is noted first: left pending, it
    // would hold this one at low gain.
    if (aka_hp_task_take_missed()) {
        aka_hp_logic_wake_missed(hp, now_ms());
    }
    int step = WAKE_ASKED;
    if (atomic_compare_exchange_strong(&wake_step, &step, WAKE_AT_WORK)) {
        const uint32_t from = now_ms();
        aka_hp_logic_wake(hp, atomic_load(&wake_same_plug), from);
        ESP_LOGI(TAG, "wake: ready after %u ms, volume=%d", (unsigned)(now_ms() - from),
                 aka_hp_port_volume());
        aka_hp_dsd_report_unmute();
        looked(hp);
        if (atomic_exchange(&wake_step, WAKE_NONE) == WAKE_AT_WORK) {
            xSemaphoreGive(woken);
        }
    }
    // Before any command or setting acts on what was known before that wake.
    (void)aka_hp_logic_catch_up(hp, now_ms());
}

static void set_import_state(const aka_hp_import_state_t *next)
{
    portENTER_CRITICAL(&shared);
    import_state = *next;
    portEXIT_CRITICAL(&shared);
    aka_ui_redraw();
}

void aka_hp_task_import_start(void)
{
    if (task == NULL) {
        return;
    }
    const aka_hp_import_state_t running = {.running = true};
    set_import_state(&running);
    atomic_store(&import_wanted, true);
    xSemaphoreGive(wake);
}

aka_hp_import_state_t aka_hp_task_import_state(void)
{
    portENTER_CRITICAL(&shared);
    const aka_hp_import_state_t state = import_state;
    portEXIT_CRITICAL(&shared);
    return state;
}

// Under Auto the `gain` setting follows the gain in force, so that the menu row
// steps from what is heard. Recorded only, not applied to the DAC.
static void show_gain(const aka_hp_logic_t *hp)
{
    static int shown = -1;
    aka_cs43131_gain_t on_dac = AKA_CS43131_GAIN_LOW;
    if (!aka_hp_port_auto()) {
        shown = -1;
        return;
    }
    if (!aka_hp_port_gain_now(&on_dac)) {
        return;
    }
    const int gain = (int)aka_hp_logic_shown_gain(hp, on_dac);
    if (gain == shown) {
        return;
    }
    shown = gain;
    int32_t saved = 0;
    if (aka_settings_get_int("gain", &saved) == ESP_OK && saved == gain) {
        return;
    }
    atomic_fetch_add(&own_gain_events, 1);
    const esp_err_t err = aka_settings_record_int("gain", gain);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "setting not saved rc=%s", esp_err_to_name(err));
    }
}

// The `gain` or `gain_auto` setting was set. A gain picked by hand ends Auto;
// Auto switched off keeps the gain it had picked, or `low` without one: the
// `gain` setting's own value was never chosen by anyone.
static void follow_settings(aka_hp_logic_t *hp, bool *was_auto)
{
    const bool by_hand = atomic_exchange(&gain_changed, false);
    const bool toggled = atomic_exchange(&auto_changed, false);
    if (!by_hand && !toggled) {
        return;
    }
    bool is_auto = aka_hp_port_auto();
    esp_err_t err = ESP_OK;
    if (by_hand && !toggled && is_auto) {
        err = aka_settings_set_int("gain_auto", 0);
        is_auto = false;
    } else if (*was_auto && !is_auto && !by_hand) {
        aka_cs43131_gain_t on_dac = AKA_CS43131_GAIN_LOW;
        const bool on = aka_hp_port_gain_now(&on_dac);
        err = aka_settings_set_int("gain", on ? aka_hp_logic_shown_gain(hp, on_dac)
                                              : aka_hp_logic_auto_off_gain(hp));
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "setting not saved rc=%s", esp_err_to_name(err));
    }
    *was_auto = is_auto;
    aka_hp_logic_settings_changed(hp);
}

static void serve(aka_hp_logic_t *hp)
{
    if (atomic_exchange(&request_waiting, false)) {
        request.result = aka_hp_command(hp, request.cmd, request.arg, now_ms(), request.why,
                                        sizeof(request.why));
        // It took longer than a poll may be late, and it looked at the jack.
        if (request.cmd == AKA_HP_CMD_MEASURE && request.result == ESP_OK) {
            looked(hp);
        }
        xSemaphoreGive(done);
    }
    if (atomic_exchange(&import_wanted, false)) {
        (void)aka_hp_logic_catch_up(hp, now_ms());
        static char why[64];
        aka_hp_import_state_t state = {.done = true};
        state.err = aka_hp_command_import_all(&state.result, why, sizeof(why));
        set_import_state(&state);
    }
}

static void headphones_task(void *arg)
{
    (void)arg;
    static aka_hp_logic_t hp;
    hp = aka_hp_logic_start();
    bool was_auto = aka_hp_port_auto();
    uint32_t next_poll = now_ms();
    bool stack_logged = false;
    for (;;) {
        const int32_t wait = (int32_t)(next_poll - now_ms());
        (void)xSemaphoreTake(wake, wait > 0 ? pdMS_TO_TICKS(wait) : 0);
        serve_wake(&hp);
        follow_settings(&hp, &was_auto);
        (void)aka_hp_logic_catch_up(&hp, now_ms()); // the wait may have run out
        serve(&hp);
        if ((int32_t)(now_ms() - next_poll) >= 0) {
            if (!aka_hp_task_polled_lately()) {
                aka_hp_logic_stalled(&hp); // before the poll finds a plug "still" in
            }
            aka_hp_logic_poll(&hp, now_ms());
            looked(&hp);
            next_poll = now_ms() + AKA_HP_POLL_MS;
        }
        publish_plug(&hp);
        show_gain(&hp);
        if (!stack_logged && hp.state == AKA_HP_IN) {
            stack_logged = true;
            ESP_LOGI(TAG, "task stack free=%u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
        }
    }
}

// Runs in the event task, which must not set a setting: only takes note.
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == AKA_EVENT_PLAY_STARTED || id == AKA_EVENT_PLAY_STOPPED) {
        aka_hp_port_user_moved();
        return;
    }
    const aka_event_setting_t *changed = data;
    if (id != AKA_EVENT_SETTING_CHANGED || changed == NULL) {
        return;
    }
    if (strcmp(changed->key, "gain") == 0) {
        if (atomic_load(&own_gain_events) > 0) { // only this handler takes away
            atomic_fetch_sub(&own_gain_events, 1);
            return;
        }
        atomic_store(&gain_changed, true);
    } else if (strcmp(changed->key, "gain_auto") == 0) {
        atomic_store(&auto_changed, true);
    } else {
        return;
    }
    if (wake != NULL) {
        xSemaphoreGive(wake);
    }
}

// The saved gain may be high and the headphones may be others: low first.
static esp_err_t safe_init(void)
{
    const esp_err_t err = aka_hp_port_set_gain(AKA_CS43131_GAIN_LOW);
    aka_hp_sound_restore();
    // ESP_ERR_INVALID_STATE: the DAC is off; the gain is noted for its start.
    return err == ESP_ERR_INVALID_STATE ? ESP_OK : err;
}

static esp_err_t task_init(void)
{
    wake = xSemaphoreCreateBinary();
    done = xSemaphoreCreateBinary();
    callers = xSemaphoreCreateMutex();
    wakers = xSemaphoreCreateMutex();
    woken = xSemaphoreCreateBinary();
    if (wake == NULL || done == NULL || callers == NULL || wakers == NULL || woken == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = aka_hp_commands_init();
    if (err == ESP_OK) {
        err = esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    }
    if (err != ESP_OK) {
        return err;
    }
    // Stack in PSRAM: internal RAM is scarce. The task writes NVS, which is safe
    // on such a stack only with CONFIG_SPIRAM_XIP_FROM_PSRAM (sdkconfig.defaults);
    // it must not call esp_light_sleep_start().
    return xTaskCreatePinnedToCoreWithCaps(headphones_task, "hp", TASK_STACK_BYTES, NULL,
                                           TASK_PRIORITY, &task, TASK_CORE,
                                           MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS
               ? ESP_OK
               : ESP_ERR_NO_MEM;
}

AKA_MODULE(aka_headphones_safe, safe_init, SAFE_PRIORITY);
AKA_MODULE(aka_headphones, task_init, TASK_MODULE_PRIORITY);
