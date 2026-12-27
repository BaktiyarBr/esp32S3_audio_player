// The power saving task: it looks five times a second (and at once after an
// event) at what the player does, and sets the CPU frequency, the backlight,
// the display, the DAC and the light sleep to match. It also runs the auto-off
// timer and the low-battery policy.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "../aka_audio/aka_audio_port.h"
#include "../aka_audio/aka_audio_priv.h"
#include "../aka_ota/aka_ota_app.h"
#include "../aka_wifi/aka_wifi_priv.h"
#include "aka_audio.h"
#include "aka_ble.h"
#include "aka_dsp.h"
#include "aka_events.h"
#include "aka_lcd.h"
#include "aka_module.h"
#include "aka_pm_ble.h"
#include "aka_pm_board.h"
#include "aka_power.h"
#include "aka_session.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/esp_clk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define TICK_MS 200
// Core 0, above the UI, below audio and input.
#define TASK_PRIORITY 4
#define TASK_CORE 0
#define TASK_STACK_BYTES 4096
#define MODULE_PRIORITY 400 // a feature: the gauge's first reading comes later
#define FREQ_HOLD_MS 2000   // a seek stops the output for a moment
// A console line or a UART wake-up keeps the chip awake as long as a key press
// does: a sleeping chip loses what is sent first.
#define CONSOLE_HOLD_MS AKA_PM_SLEEP_MS
#define DIM_DIVIDER 4
#define MS_PER_MIN 60000u
#define MS_PER_S 1000u
#define HZ_PER_MHZ 1000000
#define DEFAULT_BL_TIMEOUT_S 10
#define LOCAL_MODE "local"

#if CONFIG_AKA_PM_DRYRUN
#define POWER_OFF_DRY true
#else
#define POWER_OFF_DRY false
#endif

static const char *TAG = "pm";

// What the battery policy wants done.
#define DO_LIMIT 0x1u
#define DO_WARN 0x2u
#define DO_CANCEL 0x4u
#define DO_POWER_OFF 0x8u

// Written by events and the gauge, read by the task; behind `mux`.
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
    uint32_t inputs; // counts user input
    uint32_t input_ms;
    unsigned actions;
    bool relight; // the backlight was set by somebody else
    bool charge_changed; // auto-off may count again
    bool wifi;
    bool other_mode;
    aka_pm_battery_t battery;
} inbox;

static atomic_bool underran;
static atomic_uint underrun_base;
static atomic_uint output_off_ms;
static atomic_bool had_output;
static atomic_bool ble_updating;

// Behind `mux` too: what `pm status` shows.
static struct {
    aka_pm_state_t state;
    aka_pm_state_t next;
    uint32_t next_at_ms; // AKA_PM_NEVER if none
    uint32_t sleeps;
    uint32_t autooff_at_ms; // AKA_PM_NEVER if off
    const char *awake;      // why there is no light sleep
} shown = {.next_at_ms = AKA_PM_NEVER, .autooff_at_ms = AKA_PM_NEVER, .awake = "not idle"};

static TaskHandle_t task;
// Too large for the stack, and internal RAM is scarce: in PSRAM. The task's own.
static aka_session_info_t *session;

// Used by the task only.
static struct {
    aka_pm_machine_t machine;
    uint32_t inputs_seen;
    uint32_t busy_ms;
    bool playing;
    bool working; // a library scan or a firmware update
    int logged_state; // -1: none yet
    int light_percent;
    bool display_on;
    int32_t autooff_min;
    uint32_t autooff_from_ms; // when the setting was chosen
    bool autooff_done;
    uint32_t sleeps;
} run;

static uint32_t now_ms(void)
{
    return aka_pm_port_now_ms();
}

static void poke(void)
{
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

// ---------------- the low-battery policy's inputs ----------------

// `mux` held.
static void take_step(aka_pm_battery_step_t step)
{
    inbox.battery = step.battery;
    inbox.actions |= (step.limit ? DO_LIMIT : 0) | (step.warn ? DO_WARN : 0) |
                     (step.cancel ? DO_CANCEL : 0) | (step.power_off ? DO_POWER_OFF : 0);
}

void aka_pm_on_reading(aka_pm_reading_t reading)
{
    const uint32_t now = now_ms();
    portENTER_CRITICAL(&mux);
    take_step(aka_pm_battery_reading(inbox.battery, reading, now));
    portEXIT_CRITICAL(&mux);
    poke();
}

// ---------------- events ----------------

static void user_input(void)
{
    const uint32_t now = now_ms();
    portENTER_CRITICAL(&mux);
    inbox.inputs++;
    inbox.input_ms = now;
    portEXIT_CRITICAL(&mux);
}

static void on_battery_event(aka_event_id_t id, const void *data)
{
    const uint32_t now = now_ms();
    const bool charging = aka_power_status().state == AKA_CHARGE_CHARGING;
    const aka_event_charge_t *charge = data;
    portENTER_CRITICAL(&mux);
    if (id == AKA_EVENT_BATT_LOW) {
        take_step(aka_pm_battery_low(inbox.battery));
    } else if (id == AKA_EVENT_BATT_CRITICAL) {
        take_step(aka_pm_battery_critical(inbox.battery, charging, now));
    } else if (charge->state == AKA_CHARGE_CHARGING) {
        take_step(aka_pm_battery_charging(inbox.battery));
    }
    portEXIT_CRITICAL(&mux);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    switch (id) {
    case AKA_EVENT_KEY:
    case AKA_EVENT_LOCKED_KEY:
    case AKA_EVENT_PWR_KEY_DOWN:
    case AKA_EVENT_PWR_KEY_UP:
    case AKA_EVENT_LOCK_CHANGED:
        user_input();
        break;
    case AKA_EVENT_BATT_LOW:
    case AKA_EVENT_BATT_CRITICAL:
        on_battery_event((aka_event_id_t)id, data);
        user_input(); // the warning has to be seen
        break;
    case AKA_EVENT_CHARGE_CHANGED:
        on_battery_event((aka_event_id_t)id, data);
        portENTER_CRITICAL(&mux);
        inbox.charge_changed = true; // ends a light sleep
        portEXIT_CRITICAL(&mux);
        if (((const aka_event_charge_t *)data)->state == AKA_CHARGE_CHARGING) {
            user_input(); // plugged in
        }
        break;
    case AKA_EVENT_PLAY_TRACK_CHANGED:
    case AKA_EVENT_PLAY_STOPPED:
        atomic_store(&underran, false); // the next track starts low again
        break;
    case AKA_EVENT_PLAY_STARTED:
        break;
    case AKA_EVENT_WIFI_UP:
    case AKA_EVENT_WIFI_DOWN:
        portENTER_CRITICAL(&mux);
        inbox.wifi = id == AKA_EVENT_WIFI_UP;
        portEXIT_CRITICAL(&mux);
        break;
    case AKA_EVENT_MODE_CHANGED: {
        const bool other = strcmp(((const aka_event_mode_t *)data)->new_mode, LOCAL_MODE) != 0;
        portENTER_CRITICAL(&mux);
        inbox.other_mode = other;
        portEXIT_CRITICAL(&mux);
        break;
    }
    case AKA_EVENT_SETTING_CHANGED:
        if (strcmp(((const aka_event_setting_t *)data)->key, "backlight") != 0) {
            return;
        }
        portENTER_CRITICAL(&mux);
        inbox.relight = true;
        portEXIT_CRITICAL(&mux);
        break;
    default:
        return;
    }
    poke();
}

#if CONFIG_AKA_BLE
static void on_ble_update(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const aka_ble_event_update_t *update = data;
    atomic_store(&ble_updating, aka_pm_ble_step_holds(update->step));
    poke();
}
#endif

// ---------------- CPU frequency ----------------

static bool eq_active(void)
{
    if (!aka_dsp_eq_enabled()) {
        return false;
    }
    for (size_t i = 0; i < AKA_DSP_BANDS; i++) {
        aka_dsp_band_t band;
        if (aka_dsp_eq_band(i, &band) == ESP_OK && band.gain_db != 0.0f) {
            return true;
        }
    }
    return false; // flat: the equaliser does nothing
}

static void apply_frequency(bool streaming, bool working)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    const int rate = audio_state.rate;
    const int bits = audio_state.bits;
    const uint32_t flags = audio_state.flags;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    const aka_pm_load_t load = {
        .streaming = streaming,
        .busy = working || aka_pm_console_boost(),
        .rate = rate,
        .bits = bits,
        .bitperfect = (flags & AKA_AUDIO_BITPERFECT) != 0,
        .eq_active = streaming && eq_active(),
        .underran = atomic_load(&underran),
    };
    aka_pm_set_max_mhz(aka_pm_max_mhz(load));
}

static uint32_t underruns(void)
{
    aka_audio_stats_t stats = {0};
    return aka_audio_stats(&stats) == ESP_OK ? stats.underruns : 0;
}

// Runs in the task that starts or stops the output, with the engine's control
// lock held: before the output takes its CPU lock.
void aka_pm_on_output(bool on)
{
    const uint32_t now = now_ms();
    if (on) {
        atomic_store(&underrun_base, underruns());
        atomic_store(&had_output, true);
        aka_pm_dac_output(true, now); // first: the task must not set 80 MHz now
        apply_frequency(true, false);
        return;
    }
    atomic_store(&output_off_ms, now);
    aka_pm_dac_output(false, now);
}

static void follow_frequency(uint32_t now)
{
    bool on = aka_pm_dac_output_on();
    const uint32_t count = underruns();
    if (on && count > atomic_load(&underrun_base)) {
        atomic_store(&underrun_base, count); // seen: the next track starts low
        atomic_store(&underran, true);       // the higher frequency wins
    }
    // Once more if the output started or stopped meanwhile: what was set may be
    // over what the engine has just chosen.
    for (;;) {
        const bool streaming = on || (atomic_load(&had_output) &&
                                      now - atomic_load(&output_off_ms) < FREQ_HOLD_MS);
        apply_frequency(streaming, run.working);
        if (on == aka_pm_dac_output_on()) {
            return;
        }
        on = !on;
    }
}

// ---------------- what the player does ----------------

static bool session_is_playing(void)
{
    return aka_session_info(session) == ESP_OK && session->state == AKA_SESSION_PLAYING;
}

// An update writes the flash: no sleep and no auto-off until it is over. One
// over Bluetooth counts from the start of its transfer.
static bool updating(void)
{
#if CONFIG_AKA_OTA
    if (aka_ota_app_busy()) {
        return true;
    }
#endif
    return atomic_load(&ble_updating);
}

// Loading or scanning: the library's worker task lives only that long.
// aka_library_get_stats() tells it too, but logs a line at every call.
static bool library_busy(void)
{
    return xTaskGetHandle("library") != NULL;
}

static void look_around(uint32_t now)
{
    const bool session_playing = session_is_playing();
    run.working = library_busy() || updating();
    run.playing = aka_pm_dac_output_on() || session_playing;
    if (run.playing || run.working) {
        run.busy_ms = now;
    }
}

static int32_t setting(const char *key, int32_t fallback)
{
    int32_t value = fallback;
    return aka_settings_get_int(key, &value) == ESP_OK ? value : fallback;
}

// ---------------- battery ----------------

static void pause_playback(void)
{
    if (session_is_playing()) {
        const esp_err_t err = aka_session_cmd(AKA_SESSION_CMD_PLAY_PAUSE, 0);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "pause rc=%s", esp_err_to_name(err));
        }
    }
}

static void power_off(const char *reason)
{
    ESP_LOGI(TAG, "%s: power off", reason);
    const esp_err_t err = aka_power_off(POWER_OFF_DRY);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "power off rc=%s", esp_err_to_name(err));
    }
}

static void battery_actions(uint32_t now)
{
    portENTER_CRITICAL(&mux);
    take_step(aka_pm_battery_tick(inbox.battery, now));
    const unsigned actions = inbox.actions;
    const bool limited = inbox.battery.limited;
    const bool counting = inbox.battery.counting;
    inbox.actions = 0;
    portEXIT_CRITICAL(&mux);

    if (limited != aka_pm_volume_limited()) {
        aka_pm_volume_limit(limited);
        ESP_LOGI(TAG, "volume limit %s", limited ? "80" : "off");
    }
    if (actions & DO_LIMIT) {
        (void)aka_ui_toast("LOW BATTERY, VOLUME MAX 80%"); // logged by the UI
    }
    if (actions & DO_CANCEL) {
        ESP_LOGI(TAG, "critical countdown cancelled");
    }
    // A warning that was cancelled before it was seen does not pause.
    if ((actions & DO_WARN) && counting) {
        ESP_LOGW(TAG, "battery critical, power off in %d s", AKA_PM_COUNTDOWN_MS / 1000);
        user_input(); // also for one that a reading started: light the screen
        pause_playback();
        (void)aka_ui_toast("BATTERY CRITICAL");
    }
    if (actions & DO_POWER_OFF) {
        power_off("battery critical");
    }
}

// ---------------- backlight and display ----------------

static void log_state(void)
{
    if ((int)run.machine.state != run.logged_state) {
        run.logged_state = (int)run.machine.state;
        ESP_LOGI(TAG, "state=%s cpu_mhz=%d", aka_pm_state_name(run.machine.state),
                 aka_pm_max_now_mhz());
    }
}

static void apply_light(aka_pm_light_t light, bool relight)
{
    const int full = (int)setting("backlight", AKA_LCD_BACKLIGHT_DEFAULT);
    const int dim = full / DIM_DIVIDER > 0 || full == 0 ? full / DIM_DIVIDER : 1;
    const int percent = light == AKA_PM_LIGHT_FULL ? full
                        : light == AKA_PM_LIGHT_DIM ? dim
                                                    : 0;
    if (percent != run.light_percent || relight) {
        run.light_percent = percent;
        (void)aka_lcd_set_backlight(percent); // logged by the driver
    }
}

static void apply_display(bool on)
{
    if (on != run.display_on) {
        run.display_on = on;
        aka_pm_display(on);
    }
}

// ---------------- the machine ----------------

// Takes new user input into the machine. Returns whether there was any.
static bool take_input(bool *relight)
{
    portENTER_CRITICAL(&mux);
    const uint32_t inputs = inbox.inputs;
    const uint32_t input_ms = inbox.input_ms;
    *relight = *relight || inbox.relight;
    inbox.relight = false;
    inbox.charge_changed = false; // seen by this tick
    portEXIT_CRITICAL(&mux);
    if (inputs == run.inputs_seen) {
        return false;
    }
    run.inputs_seen = inputs;
    run.machine = aka_pm_machine_input(run.machine, input_ms);
    run.autooff_done = false;
    return true;
}

static bool may_sleep(void)
{
    portENTER_CRITICAL(&mux);
    const bool held = inbox.wifi || inbox.other_mode || inbox.battery.counting;
    portEXIT_CRITICAL(&mux);
    return !held && !run.playing && !run.working && !aka_pm_controls_held();
}

// The Wi-Fi setup network is open: its name and password are on the display,
// to be typed on a phone.
static bool setup_network_open(void)
{
#if CONFIG_AKA_WIFI
    return aka_wifi_core_status().ap;
#else
    return false;
#endif
}

static aka_pm_view_t step_machine(uint32_t now)
{
    const aka_pm_conditions_t conditions = {
        .now_ms = now,
        .busy_ms = run.busy_ms,
        .backlight_timeout_s = (uint32_t)setting("bl_timeout", DEFAULT_BL_TIMEOUT_S),
        .may_sleep = may_sleep(),
        .waiting_for_user = setup_network_open(),
    };
    const aka_pm_view_t view = aka_pm_machine_step(run.machine, conditions);
    run.machine = view.machine;
    return view;
}

// Paused or stopped long enough: the DAC and its rail go off.
static void dac_down_if_idle(uint32_t now)
{
    if (!run.playing && !aka_pm_dac_is_down() &&
        now - aka_pm_dac_used_ms() >= AKA_PM_DAC_OFF_MS) {
        (void)aka_pm_dac_down(); // refuses if it is off already
    }
}

// ---------------- auto-off ----------------

// Playing, scanning, updating, Wi-Fi or another mode. And external power: the player
// cannot switch itself off then, and would be left half shut down. A dry run
// cuts nothing and may happen on the cable.
static bool autooff_held(void)
{
    portENTER_CRITICAL(&mux);
    const bool in_use = inbox.wifi || inbox.other_mode;
    portEXIT_CRITICAL(&mux);
    const aka_charge_state_t charge = aka_power_status().state;
    const bool external = charge == AKA_CHARGE_CHARGING || charge == AKA_CHARGE_FULL;
    return run.playing || run.working || in_use || (external && !POWER_OFF_DRY);
}

// The time at which auto-off is due, AKA_PM_NEVER if it is not.
static uint32_t autooff_due(uint32_t now)
{
    const int32_t minutes = setting("autooff", 0);
    if (minutes != run.autooff_min) {
        run.autooff_min = minutes;
        run.autooff_from_ms = now; // a new choice counts from now
        run.autooff_done = false;
    }
    // The idle time starts again after anything that holds auto-off.
    if (autooff_held()) {
        run.autooff_from_ms = now;
        run.autooff_done = false;
        return AKA_PM_NEVER;
    }
    if (minutes <= 0 || run.autooff_done) {
        return AKA_PM_NEVER;
    }
    const uint32_t input = now - run.machine.input_ms;
    const uint32_t busy = now - run.busy_ms;
    const uint32_t chosen = now - run.autooff_from_ms;
    uint32_t idle = input < busy ? input : busy;
    idle = idle < chosen ? idle : chosen;
    const uint32_t wanted = (uint32_t)minutes * MS_PER_MIN;
    return now + (wanted > idle ? wanted - idle : 0);
}

static void auto_off(uint32_t now)
{
    const uint32_t due = autooff_due(now);
    portENTER_CRITICAL(&mux);
    shown.autooff_at_ms = due;
    portEXIT_CRITICAL(&mux);
    if (due == now) {
        run.autooff_done = true; // once; after a dry run nothing repeats
        power_off("auto-off");
    }
}

// ---------------- light sleep ----------------

// NULL if the chip may sleep now.
static const char *awake_reason(void)
{
    if (run.machine.state != AKA_PM_IDLE_SLEEP) {
        return "not idle";
    }
    if (aka_pm_console_holds(CONSOLE_HOLD_MS)) {
        return "console";
    }
    if (!aka_pm_dac_is_down() && aka_pm_port_dac_snapshot().on) {
        return "dac on";
    }
    // The Bluetooth controller holds one while it is on (modem sleep is off), so
    // advertising and connections are never put to sleep.
    const aka_pm_locks_t locks = aka_pm_locks(false);
    return locks.cpu + locks.apb + locks.no_sleep > 0 ? "pm lock" : NULL;
}

// Between two sleeps: whether to sleep again.
static bool keep_sleeping(void)
{
    const uint32_t now = now_ms();
    portENTER_CRITICAL(&mux);
    const bool news =
        inbox.inputs != run.inputs_seen || inbox.actions != 0 || inbox.charge_changed;
    const uint32_t autooff_at = shown.autooff_at_ms;
    portEXIT_CRITICAL(&mux);
    const bool due = autooff_at != AKA_PM_NEVER && (int32_t)(now - autooff_at) >= 0;
    return !news && !due && may_sleep() && awake_reason() == NULL;
}

static void show_awake(const char *reason)
{
    portENTER_CRITICAL(&mux);
    const char *before = shown.awake;
    shown.awake = reason != NULL ? reason : "none";
    shown.sleeps = run.sleeps;
    portEXIT_CRITICAL(&mux);
    if (run.machine.state == AKA_PM_IDLE_SLEEP && reason != NULL && strcmp(before, reason) != 0) {
        ESP_LOGI(TAG, "light sleep held off: %s", reason);
    }
}

static void sleep_if_idle(void)
{
    const char *reason = awake_reason();
    show_awake(reason);
    if (reason != NULL) {
        return;
    }
    const uint32_t before = run.sleeps;
    const aka_pm_wake_t wake = aka_pm_sleep_run(keep_sleeping, &run.sleeps);
    ESP_LOGI(TAG, "awake after %u sleeps (%s)", (unsigned)(run.sleeps - before),
             wake == AKA_PM_WOKE_INPUT  ? "control"
             : wake == AKA_PM_WOKE_UART ? "serial"
                                        : "timer");
    if (wake == AKA_PM_WOKE_INPUT) {
        user_input();
    } else if (wake == AKA_PM_WOKE_UART) {
        aka_pm_console_note();
    }
    poke(); // look again at once
}

// The transition from display_off to idle_sleep: the DAC goes off, then the
// state changes unless a key or the encoder came in between.
static void enter_idle_sleep(void)
{
    const uint32_t inputs = run.machine.inputs;
    if (!aka_pm_dac_is_down()) {
        (void)aka_pm_dac_down();
    }
    bool relight = false;
    (void)take_input(&relight);
    run.machine = aka_pm_machine_sleep(run.machine, inputs);
}

static void tick(void)
{
    bool relight = false;
    (void)take_input(&relight);
    const uint32_t now = now_ms();
    look_around(now);
    battery_actions(now);
    follow_frequency(now);
    const aka_pm_view_t view = step_machine(now);
    log_state();
    apply_display(view.display_on);
    apply_light(view.light, relight);
    dac_down_if_idle(now);
    auto_off(now);
    if (view.sleep_due) {
        enter_idle_sleep();
        log_state();
    }
    portENTER_CRITICAL(&mux);
    shown.state = run.machine.state;
    shown.next = view.next;
    shown.next_at_ms = view.next_in_ms == AKA_PM_NEVER ? AKA_PM_NEVER : now + view.next_in_ms;
    portEXIT_CRITICAL(&mux);
    sleep_if_idle();
}

static void pm_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TICK_MS));
        tick();
    }
}

// ---------------- pm status ----------------

static long seconds_until(uint32_t at_ms, uint32_t now)
{
    const int32_t left = (int32_t)(at_ms - now);
    return left > 0 ? (long)((uint32_t)left / MS_PER_S) : 0;
}

void aka_pm_print_status(void)
{
    const uint32_t now = now_ms();
    portENTER_CRITICAL(&mux);
    const aka_pm_state_t state = shown.state;
    const aka_pm_state_t next = shown.next;
    const uint32_t next_at = shown.next_at_ms;
    const uint32_t sleeps = shown.sleeps;
    const uint32_t autooff_at = shown.autooff_at_ms;
    const char *awake = shown.awake;
    portEXIT_CRITICAL(&mux);

    printf("pm: state=%s cpu_mhz=%d max_mhz=%d", aka_pm_state_name(state),
           esp_clk_cpu_freq() / HZ_PER_MHZ, aka_pm_max_now_mhz());
    if (next_at == AKA_PM_NEVER) {
        printf(" next=none\n");
    } else {
        printf(" next=%s in_s=%ld\n", aka_pm_state_name(next), seconds_until(next_at, now));
    }
    const aka_pm_locks_t locks = aka_pm_locks(true);
    printf("pm: locks cpu=%d apb=%d no_sleep=%d\n", locks.cpu, locks.apb, locks.no_sleep);
    printf("pm: dac=%s awake=%s sleeps=%u volume_limit=%s", aka_pm_dac_is_down() ? "down" : "up",
           awake, (unsigned)sleeps, aka_pm_volume_limited() ? "80" : "off");
    if (autooff_at == AKA_PM_NEVER) {
        printf(" autooff_s=off\n");
    } else {
        printf(" autooff_s=%ld\n", seconds_until(autooff_at, now));
    }
    printf("pm: stack_free=%u dry_run=%d\n",
           task != NULL ? (unsigned)uxTaskGetStackHighWaterMark(task) : 0u, POWER_OFF_DRY);
}

// ---------------- boot ----------------

static esp_err_t pm_init(void)
{
    aka_pm_sleep_setup();
    const uint32_t now = now_ms();
    run.machine = aka_pm_machine_init(now);
    run.busy_ms = now;
    run.logged_state = -1;
    run.light_percent = -1;
    run.display_on = true;
    aka_pm_dac_touch(now);
    session = heap_caps_calloc(1, sizeof(*session), MALLOC_CAP_SPIRAM);
    if (session == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(pm_task, "pm", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &task,
                                TASK_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_event_handler_register(AKA_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
#if CONFIG_AKA_BLE
    if (err == ESP_OK) {
        err = esp_event_handler_register(AKA_BLE_EVENT, AKA_BLE_EVENT_UPDATE, on_ble_update,
                                         NULL);
    }
#endif
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "event handler rc=%s", esp_err_to_name(err));
    }
    return err;
}

AKA_MODULE(pm, pm_init, MODULE_PRIORITY);
