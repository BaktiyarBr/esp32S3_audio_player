// Internal pieces of aka_pm. aka_pm_policy.c, aka_pm_battery.c, aka_pm_dac.c
// and aka_pm_waiting.c are plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_cs43131.h"
#include "aka_events.h"
#include "esp_err.h"

// ---------------- power states (aka_pm_policy.c) ----------------

#define AKA_PM_DIM_MS 3000              // dimmed this long before the light goes out
#define AKA_PM_DISPLAY_OFF_MS 60000     // idle time until the display powers down
#define AKA_PM_SLEEP_MS 60000           // paused with no input until light sleep
#define AKA_PM_DAC_OFF_MS 30000         // paused until the DAC powers down
#define AKA_PM_NEVER UINT32_MAX

typedef enum {
    AKA_PM_ACTIVE,
    AKA_PM_DIM, // the backlight dims, then goes out
    AKA_PM_DISPLAY_OFF,
    AKA_PM_IDLE_SLEEP,
} aka_pm_state_t;

typedef enum {
    AKA_PM_LIGHT_FULL,
    AKA_PM_LIGHT_DIM,
    AKA_PM_LIGHT_OFF,
} aka_pm_light_t;

// A value: the functions return a changed copy. Times are milliseconds of one
// clock that wraps.
typedef struct {
    aka_pm_state_t state;
    uint32_t input_ms; // last user input
    uint32_t inputs;   // counts them, to notice one during a transition
} aka_pm_machine_t;

typedef struct {
    uint32_t now_ms;
    uint32_t busy_ms;          // last time something played or worked
    uint32_t backlight_timeout_s; // 0: the light never goes out
    bool may_sleep;            // nothing forbids idle_sleep
    // The display shows something the user has to read, with no control to
    // touch: it stays lit, and the idle time starts after it.
    bool waiting_for_user;
} aka_pm_conditions_t;

typedef struct {
    aka_pm_machine_t machine;
    aka_pm_light_t light;
    bool display_on;
    bool sleep_due;        // enter idle_sleep with aka_pm_machine_sleep()
    aka_pm_state_t next;   // the state that comes next without input
    uint32_t next_in_ms;   // AKA_PM_NEVER if none
} aka_pm_view_t;

aka_pm_machine_t aka_pm_machine_init(uint32_t now_ms);
// A key, the encoder or another event that wakes the player: any transition is
// cancelled and the state is active again.
aka_pm_machine_t aka_pm_machine_input(aka_pm_machine_t machine, uint32_t now_ms);
aka_pm_view_t aka_pm_machine_step(aka_pm_machine_t machine, aka_pm_conditions_t conditions);
// The end of the transition to idle_sleep, which began when `inputs` had been
// counted. An input since then cancels it.
aka_pm_machine_t aka_pm_machine_sleep(aka_pm_machine_t machine, uint32_t inputs);
const char *aka_pm_state_name(aka_pm_state_t state);

// ---------------- something to read (aka_pm_waiting.c) ----------------

// The `waiting_for_user` of now.
bool aka_pm_waiting_for_user(void);

// ---------------- CPU frequency (aka_pm_policy.c) ----------------

#define AKA_PM_MHZ_IDLE 80
#define AKA_PM_MHZ_PLAY 160
#define AKA_PM_MHZ_MAX 240

typedef struct {
    bool streaming; // the audio output runs
    bool busy;      // a scan or a benchmark: not idle
    bool transfer;  // the web server moves a file
    int rate;
    int bits;
    bool bitperfect; // DoP
    bool eq_active;
    bool underran;   // the lower frequency was too slow for this track
} aka_pm_load_t;

int aka_pm_max_mhz(aka_pm_load_t load);

// ---------------- PM locks (aka_pm_policy.c) ----------------

#define AKA_PM_LOCK_NAME_BYTES 16

typedef struct {
    char name[AKA_PM_LOCK_NAME_BYTES];
    char type[AKA_PM_LOCK_NAME_BYTES];
    int held;
} aka_pm_lock_line_t;

// One line of esp_pm_dump_locks(). false for a header or anything else.
bool aka_pm_lock_parse(const char *line, aka_pm_lock_line_t *out);
// Whether that lock forbids a light sleep now. The scheduler's own locks are
// held whenever a task runs and do not count.
bool aka_pm_lock_blocks_sleep(const aka_pm_lock_line_t *lock);

// ---------------- low battery (aka_pm_battery.c) ----------------

#define AKA_PM_VOLUME_LIMIT 80
#define AKA_PM_COUNTDOWN_MS 10000
// Low readings in a row before the player may switch off. The gauge is read
// every 5 s, so they span the warning.
#define AKA_PM_LOW_READS 3

typedef struct {
    int8_t soc_percent; // or AKA_SOC_UNKNOWN
    uint16_t millivolts;
    aka_charge_state_t state;
} aka_pm_reading_t;

// A value. The functions return the new one and what to do about it.
typedef struct {
    bool limited;        // the volume limit is in force
    bool counting;       // the critical countdown runs
    bool waiting;        // critical, but not counting: the next low reading starts
    uint32_t started_ms;
    uint8_t low_reads;
} aka_pm_battery_t;

typedef struct {
    aka_pm_battery_t battery;
    bool limit;    // lower the volume to the limit and say so
    bool warn;     // pause and show the warning: the countdown started
    bool cancel;   // the countdown was cancelled
    bool power_off;
} aka_pm_battery_step_t;

// What a wanted volume (0..100) becomes: lowered to AKA_PM_VOLUME_LIMIT while
// the limit is in force, never raised. A value outside the range stays as it is,
// to be refused by its receiver.
int aka_pm_limit_volume(bool limited, int volume);
aka_pm_battery_step_t aka_pm_battery_low(aka_pm_battery_t battery);
aka_pm_battery_step_t aka_pm_battery_critical(aka_pm_battery_t battery, bool charging,
                                              uint32_t now_ms);
aka_pm_battery_step_t aka_pm_battery_charging(aka_pm_battery_t battery);
// Every gauge reading, a failed one too.
aka_pm_battery_step_t aka_pm_battery_reading(aka_pm_battery_t battery, aka_pm_reading_t reading,
                                             uint32_t now_ms);
aka_pm_battery_step_t aka_pm_battery_tick(aka_pm_battery_t battery, uint32_t now_ms);

// ---------------- DAC power (aka_pm_dac.c) ----------------

// Powers the idle DAC down. ESP_ERR_INVALID_STATE if it is off already, audio
// is being put out, or it was used within the last AKA_PM_DAC_OFF_MS.
esp_err_t aka_pm_dac_down(void);
// Powers it up again with the volume, gain and DoP it had; on failure it stays
// off. Does nothing if aka_pm did not power it down.
esp_err_t aka_pm_dac_up(void);
bool aka_pm_dac_is_down(void);
// The engine starts or stops putting out audio.
void aka_pm_dac_output(bool on, uint32_t now_ms);
bool aka_pm_dac_output_on(void);
// When the DAC was last used, or the output last stopped.
uint32_t aka_pm_dac_used_ms(void);
// The DAC is used now.
void aka_pm_dac_touch(uint32_t now_ms);
// Limits the volume of the DAC to `db` until the next call.
void aka_pm_dac_set_cap(float db);
// aka_cs43131_set_volume_db() as the rest of the firmware sees it.
esp_err_t aka_pm_dac_set_volume_db(float db);

// What aka_pm_dac.c needs from the board; faked by the host tests.
void aka_pm_port_dac_lock(void);
void aka_pm_port_dac_unlock(void);
void *aka_pm_port_task(void); // the calling task
uint32_t aka_pm_port_now_ms(void);

typedef struct {
    bool on;
    uint8_t volume_steps; // of -0.5 dB
    aka_cs43131_gain_t gain;
    bool dop;
} aka_pm_dac_snapshot_t;

aka_pm_dac_snapshot_t aka_pm_port_dac_snapshot(void);
