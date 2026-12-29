// What aka_pm has to step in on and cannot ask for: the linker sends these calls
// of other components through here (see CMakeLists.txt).
#include <stdatomic.h>
#include <string.h>

#include "../aka_console/aka_console_priv.h"
#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "../aka_input/aka_input_priv.h"
#include "../aka_power/aka_power_priv.h"
#include "aka_dsp.h"
#include "aka_pm_board.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define US_PER_MS 1000

// ---------------- what the DAC logic needs from the board ----------------

static StaticSemaphore_t dac_storage;
static SemaphoreHandle_t dac_lock;

__attribute__((constructor)) static void create_lock(void)
{
    dac_lock = xSemaphoreCreateMutexStatic(&dac_storage);
}

void aka_pm_port_dac_lock(void)
{
    xSemaphoreTake(dac_lock, portMAX_DELAY);
}

void aka_pm_port_dac_unlock(void)
{
    xSemaphoreGive(dac_lock);
}

void *aka_pm_port_task(void)
{
    return xTaskGetCurrentTaskHandle();
}

uint32_t aka_pm_port_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

aka_pm_dac_snapshot_t aka_pm_port_dac_snapshot(void)
{
    aka_cs43131_port_lock();
    const aka_pm_dac_snapshot_t snapshot = {.on = cs43131_state.on,
                                            .volume_steps = cs43131_state.volume_steps,
                                            .gain = cs43131_state.gain,
                                            .dop = cs43131_state.dop};
    aka_cs43131_port_unlock();
    return snapshot;
}

// ---------------- one reader of the key ladders at a time ----------------

// The input task samples the ladders, and this component reads them between two
// sleeps. The ADC driver refuses a second reader instead of making it wait, and
// the input task can preempt a read before it has let go of the ADC.
esp_err_t __real_aka_input_port_ladder_read(int ladder, int *permille);
esp_err_t __wrap_aka_input_port_ladder_read(int ladder, int *permille);

static StaticSemaphore_t ladder_storage;
static SemaphoreHandle_t ladder_lock;

__attribute__((constructor)) static void create_ladder_lock(void)
{
    ladder_lock = xSemaphoreCreateMutexStatic(&ladder_storage);
}

esp_err_t __wrap_aka_input_port_ladder_read(int ladder, int *permille)
{
    xSemaphoreTake(ladder_lock, portMAX_DELAY);
    const esp_err_t err = __real_aka_input_port_ladder_read(ladder, permille);
    xSemaphoreGive(ladder_lock);
    return err;
}

// ---------------- the DAC comes back before it is used ----------------

esp_err_t __real_aka_cs43131_mute(bool mute);
esp_err_t __wrap_aka_cs43131_mute(bool mute);
esp_err_t __real_cs43131_read_id(uint32_t *id, uint8_t *revision);
esp_err_t __wrap_cs43131_read_id(uint32_t *id, uint8_t *revision);
esp_err_t __wrap_aka_cs43131_set_volume_db(float db);

// The audio engine and the DSD output start with a mute. If the DAC cannot be
// brought up the call fails as for a DAC that is off.
esp_err_t __wrap_aka_cs43131_mute(bool mute)
{
    (void)aka_pm_dac_up(); // logged there
    return __real_aka_cs43131_mute(mute);
}

// The self test and `dac` ask for the chip's id.
esp_err_t __wrap_cs43131_read_id(uint32_t *id, uint8_t *revision)
{
    (void)aka_pm_dac_up();
    return __real_cs43131_read_id(id, revision);
}

esp_err_t __wrap_aka_cs43131_set_volume_db(float db)
{
    return aka_pm_dac_set_volume_db(db);
}

// ---------------- playing: the frequency is set before the lock is taken ----

void __real_aka_audio_port_pm_lock(bool on);
void __wrap_aka_audio_port_pm_lock(bool on);

void __wrap_aka_audio_port_pm_lock(bool on)
{
    aka_pm_on_output(on);
    __real_aka_audio_port_pm_lock(on);
}

// ---------------- the console ----------------

static atomic_uint console_ms;
static atomic_bool console_used;
static atomic_bool console_running; // a command is at work
static atomic_bool console_busy;    // that command is a benchmark

void aka_pm_console_note(void)
{
    atomic_store(&console_ms, aka_pm_port_now_ms());
    atomic_store(&console_used, true);
}

bool aka_pm_console_holds(uint32_t hold_ms)
{
    if (atomic_load(&console_running)) {
        return true;
    }
    // Read before the clock, so that it is never later than now.
    const uint32_t last = atomic_load(&console_ms);
    return atomic_load(&console_used) && aka_pm_port_now_ms() - last < hold_ms;
}

bool aka_pm_console_boost(void)
{
    return atomic_load(&console_busy);
}

static bool is_command(const char *line, const char *name)
{
    while (*line == ' ' || *line == '\t') {
        line++;
    }
    const size_t length = strlen(name);
    return strncmp(line, name, length) == 0
           && (line[length] == '\0' || line[length] == ' ' || line[length] == '\t');
}

void __real_aka_console_execute(const char *line);
void __wrap_aka_console_execute(const char *line);

void __wrap_aka_console_execute(const char *line)
{
    aka_pm_console_note();
    atomic_store(&console_running, true);
    if (is_command(line, "dac")) {
        (void)aka_pm_dac_up();
    }
    const bool benchmark = is_command(line, "decode");
    if (benchmark) {
        atomic_store(&console_busy, true);
        aka_pm_set_max_mhz(AKA_PM_MHZ_MAX);
    }
    __real_aka_console_execute(line);
    atomic_store(&console_busy, false);
    aka_pm_console_note(); // a long command counts from its end
    atomic_store(&console_running, false);
}

// ---------------- the setting's second name ----------------

// NVS keys have at most 15 characters, so the setting is `bl_timeout`; the
// console also takes the long name.
static const char *real_key(const char *key)
{
    return key != NULL && strcmp(key, "backlight_timeout") == 0 ? "bl_timeout" : key;
}

esp_err_t __real_aka_settings_set_text(const char *key, const char *text);
esp_err_t __wrap_aka_settings_set_text(const char *key, const char *text);
esp_err_t __real_aka_settings_show(const char *key, char *out, size_t size);
esp_err_t __wrap_aka_settings_show(const char *key, char *out, size_t size);

esp_err_t __wrap_aka_settings_set_text(const char *key, const char *text)
{
    return __real_aka_settings_set_text(real_key(key), text);
}

esp_err_t __wrap_aka_settings_show(const char *key, char *out, size_t size)
{
    return __real_aka_settings_show(real_key(key), out, size);
}

// ---------------- the volume limit of a low battery ----------------

static atomic_bool limited;
static aka_player_volume_fn player_volume; // set once at boot

esp_err_t __real_aka_dsp_set_volume(int volume);
esp_err_t __wrap_aka_dsp_set_volume(int volume);
void __real_aka_player_set_volume_handler(aka_player_volume_fn fn, void *ctx);
void __wrap_aka_player_set_volume_handler(aka_player_volume_fn fn, void *ctx);

static int limit(int volume)
{
    return aka_pm_limit_volume(atomic_load(&limited), volume);
}

esp_err_t __wrap_aka_dsp_set_volume(int volume)
{
    return __real_aka_dsp_set_volume(limit(volume));
}

// The knob goes through the player's handler, which aka_dsp calls itself with,
// inside its own file, where the wrap above does not reach.
static esp_err_t limited_player_volume(void *ctx, int percent)
{
    return player_volume(ctx, limit(percent));
}

void __wrap_aka_player_set_volume_handler(aka_player_volume_fn fn, void *ctx)
{
    player_volume = fn;
    __real_aka_player_set_volume_handler(fn != NULL ? limited_player_volume : NULL, ctx);
}

bool aka_pm_volume_limited(void)
{
    return atomic_load(&limited);
}

void aka_pm_volume_limit(bool on)
{
    atomic_store(&limited, on);
    aka_pm_dac_set_cap(on ? aka_dsp_volume_db(AKA_PM_VOLUME_LIMIT) : AKA_CS43131_VOLUME_MAX_DB);
    if (on && aka_dsp_volume() > AKA_PM_VOLUME_LIMIT) {
        (void)aka_dsp_set_volume(AKA_PM_VOLUME_LIMIT); // a failure is logged there
    }
}

// ---------------- every gauge reading ----------------

aka_power_battery_t __real_aka_power_monitor_poll(aka_power_battery_t battery,
                                                  aka_power_read_fn read, void *context);
aka_power_battery_t __wrap_aka_power_monitor_poll(aka_power_battery_t battery,
                                                  aka_power_read_fn read, void *context);

aka_power_battery_t __wrap_aka_power_monitor_poll(aka_power_battery_t battery,
                                                  aka_power_read_fn read, void *context)
{
    const aka_power_battery_t next = __real_aka_power_monitor_poll(battery, read, context);
    aka_pm_on_reading((aka_pm_reading_t){.soc_percent = next.status.soc_percent,
                                         .millivolts = next.status.millivolts,
                                         .state = next.status.state});
    return next;
}
