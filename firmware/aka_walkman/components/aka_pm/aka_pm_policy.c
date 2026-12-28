// The power states, the CPU frequency and the PM locks. Plain C, tested on the
// host.
#include <stdio.h>
#include <string.h>

#include "aka_pm_priv.h"

#define MS_PER_S 1000u
#define RATE_MAX_PLAY 48000
#define BITS_MAX_PLAY 16
#define LOCK_NAME_COLUMNS 15 // esp_pm_dump_locks() pads the name to this
#define SCHEDULER_LOCK "rtos"

aka_pm_machine_t aka_pm_machine_init(uint32_t now_ms)
{
    return (aka_pm_machine_t){.state = AKA_PM_ACTIVE, .input_ms = now_ms};
}

aka_pm_machine_t aka_pm_machine_input(aka_pm_machine_t machine, uint32_t now_ms)
{
    return (aka_pm_machine_t){
        .state = AKA_PM_ACTIVE, .input_ms = now_ms, .inputs = machine.inputs + 1};
}

static uint32_t left(uint32_t after_ms, uint32_t passed_ms)
{
    return after_ms > passed_ms ? after_ms - passed_ms : 0;
}

aka_pm_view_t aka_pm_machine_step(aka_pm_machine_t machine, aka_pm_conditions_t conditions)
{
    // Not an input of the user: `inputs` stays, only the idle time starts again.
    if (conditions.waiting_for_user) {
        machine.input_ms = conditions.now_ms;
    }
    const uint32_t idle = conditions.now_ms - machine.input_ms;
    const uint32_t paused = conditions.now_ms - conditions.busy_ms;
    const uint32_t rest = idle < paused ? idle : paused;
    const bool lit_forever = conditions.backlight_timeout_s == 0;
    const uint32_t dim_after = lit_forever ? AKA_PM_NEVER
                                           : conditions.backlight_timeout_s * MS_PER_S;
    const uint32_t dark_after = lit_forever ? AKA_PM_NEVER : dim_after + AKA_PM_DIM_MS;
    // A lit display is not powered down.
    const uint32_t display_after = dark_after > AKA_PM_DISPLAY_OFF_MS ? dark_after
                                                                      : AKA_PM_DISPLAY_OFF_MS;

    aka_pm_view_t view = {.machine = machine, .next_in_ms = AKA_PM_NEVER};
    view.light = idle < dim_after    ? AKA_PM_LIGHT_FULL
                 : idle < dark_after ? AKA_PM_LIGHT_DIM
                                     : AKA_PM_LIGHT_OFF;
    view.display_on = lit_forever || idle < display_after;

    if (!view.display_on) {
        const bool asleep = machine.state == AKA_PM_IDLE_SLEEP && conditions.may_sleep;
        view.machine.state = asleep ? AKA_PM_IDLE_SLEEP : AKA_PM_DISPLAY_OFF;
        if (!asleep && conditions.may_sleep) {
            view.next = AKA_PM_IDLE_SLEEP;
            view.next_in_ms = left(AKA_PM_SLEEP_MS, rest);
            view.sleep_due = view.next_in_ms == 0;
        }
        return view;
    }
    view.machine.state = idle < dim_after ? AKA_PM_ACTIVE : AKA_PM_DIM;
    if (!lit_forever) {
        const bool active = view.machine.state == AKA_PM_ACTIVE;
        view.next = active ? AKA_PM_DIM : AKA_PM_DISPLAY_OFF;
        view.next_in_ms = left(active ? dim_after : display_after, idle);
    }
    return view;
}

aka_pm_machine_t aka_pm_machine_sleep(aka_pm_machine_t machine, uint32_t inputs)
{
    if (machine.inputs != inputs || machine.state != AKA_PM_DISPLAY_OFF) {
        return machine; // cancelled
    }
    aka_pm_machine_t asleep = machine;
    asleep.state = AKA_PM_IDLE_SLEEP;
    return asleep;
}

const char *aka_pm_state_name(aka_pm_state_t state)
{
    switch (state) {
    case AKA_PM_ACTIVE: return "active";
    case AKA_PM_DIM: return "dim";
    case AKA_PM_DISPLAY_OFF: return "display_off";
    case AKA_PM_IDLE_SLEEP: return "idle_sleep";
    }
    return "?";
}

int aka_pm_max_mhz(aka_pm_load_t load)
{
    if (load.busy) {
        return AKA_PM_MHZ_MAX;
    }
    if (!load.streaming) {
        // A file over the network is not idle: 80 MHz is too slow for it.
        return load.transfer ? AKA_PM_MHZ_PLAY : AKA_PM_MHZ_IDLE;
    }
    const bool heavy = load.underran || load.bitperfect || load.eq_active
                       || load.rate > RATE_MAX_PLAY || load.bits > BITS_MAX_PLAY;
    return heavy ? AKA_PM_MHZ_MAX : AKA_PM_MHZ_PLAY;
}

bool aka_pm_lock_parse(const char *line, aka_pm_lock_line_t *out)
{
    if (strlen(line) <= LOCK_NAME_COLUMNS) {
        return false;
    }
    aka_pm_lock_line_t lock = {0};
    int argument = 0;
    if (sscanf(line + LOCK_NAME_COLUMNS, "%15s %d %d", lock.type, &argument, &lock.held) != 3) {
        return false;
    }
    int length = LOCK_NAME_COLUMNS;
    while (length > 0 && line[length - 1] == ' ') {
        length--;
    }
    snprintf(lock.name, sizeof(lock.name), "%.*s", length, line);
    *out = lock;
    return true;
}

bool aka_pm_lock_blocks_sleep(const aka_pm_lock_line_t *lock)
{
    return lock->held > 0 && strncmp(lock->name, SCHEDULER_LOCK, strlen(SCHEDULER_LOCK)) != 0;
}
