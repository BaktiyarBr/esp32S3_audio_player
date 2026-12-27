// The low-battery policy: the volume limit, and the countdown to power-off at a
// critical battery. Plain C, tested on the host.
//
// The gauge posts BATT_CRITICAL on a single reading, so that only starts the
// warning. The power-off needs AKA_PM_LOW_READS plausible low readings in a
// row: a bad or missing one never switches the player off. One that is not low
// ends the countdown; the next low one starts it again, with its warning.
#include "aka_dsp.h"
#include "aka_pm_priv.h"

#define CRITICAL_SOC_PERCENT 3 // as aka_power
#define RECOVERED_SOC_PERCENT 5
#define LOW_SOC_PERCENT 10
#define HYSTERESIS_PERCENT 2
// A cell that is nearly empty is below the upper value; a reading below the
// lower one cannot be true, the board would not run.
#define CRITICAL_MV_MAX 3700
#define CRITICAL_MV_MIN 2500

static aka_pm_battery_step_t unchanged(aka_pm_battery_t battery)
{
    return (aka_pm_battery_step_t){.battery = battery};
}

int aka_pm_limit_volume(bool limited, int volume)
{
    const bool over = limited && volume > AKA_PM_VOLUME_LIMIT && volume <= AKA_DSP_VOLUME_MAX;
    return over ? AKA_PM_VOLUME_LIMIT : volume;
}

aka_pm_battery_step_t aka_pm_battery_low(aka_pm_battery_t battery)
{
    aka_pm_battery_step_t step = unchanged(battery);
    step.limit = !battery.limited;
    step.battery.limited = true;
    return step;
}

static aka_pm_battery_step_t start(aka_pm_battery_t battery, uint32_t now_ms)
{
    aka_pm_battery_step_t step = unchanged(battery);
    step.battery.counting = true;
    step.battery.waiting = false;
    step.battery.started_ms = now_ms;
    step.battery.low_reads = 0;
    step.warn = true;
    return step;
}

aka_pm_battery_step_t aka_pm_battery_critical(aka_pm_battery_t battery, bool charging,
                                              uint32_t now_ms)
{
    if (charging) {
        aka_pm_battery_step_t step = unchanged(battery);
        step.battery.waiting = true;
        return step;
    }
    return battery.counting ? unchanged(battery) : start(battery, now_ms);
}

aka_pm_battery_step_t aka_pm_battery_charging(aka_pm_battery_t battery)
{
    aka_pm_battery_step_t step = unchanged(battery);
    if (battery.counting) {
        step.battery.counting = false;
        step.battery.waiting = true;
        step.cancel = true;
    }
    return step;
}

static bool is_low(aka_pm_reading_t reading)
{
    return reading.soc_percent != AKA_SOC_UNKNOWN && reading.soc_percent <= CRITICAL_SOC_PERCENT &&
           reading.millivolts >= CRITICAL_MV_MIN && reading.millivolts <= CRITICAL_MV_MAX;
}

aka_pm_battery_step_t aka_pm_battery_reading(aka_pm_battery_t battery, aka_pm_reading_t reading,
                                             uint32_t now_ms)
{
    const bool known = reading.soc_percent != AKA_SOC_UNKNOWN;
    aka_pm_battery_t next = battery;
    if (known && reading.soc_percent > LOW_SOC_PERCENT + HYSTERESIS_PERCENT) {
        next.limited = false; // BATT_LOW can come again
    }
    if (reading.state == AKA_CHARGE_CHARGING) {
        return aka_pm_battery_charging(next);
    }
    aka_pm_battery_step_t step = unchanged(next);
    if (known && reading.soc_percent > RECOVERED_SOC_PERCENT) {
        step.cancel = next.counting;
        step.battery.counting = false;
        step.battery.waiting = false;
        return step;
    }
    if (!is_low(reading)) {
        step.cancel = next.counting;
        step.battery.waiting = next.waiting || next.counting;
        step.battery.counting = false;
        return step;
    }
    if (next.waiting) { // unplugged again, or readings again, and still empty
        step = start(next, now_ms);
        step.battery.low_reads = 1;
    } else if (next.counting && next.low_reads < AKA_PM_LOW_READS) {
        step.battery.low_reads++;
    }
    return step;
}

aka_pm_battery_step_t aka_pm_battery_tick(aka_pm_battery_t battery, uint32_t now_ms)
{
    aka_pm_battery_step_t step = unchanged(battery);
    if (battery.counting && now_ms - battery.started_ms >= AKA_PM_COUNTDOWN_MS &&
        battery.low_reads >= AKA_PM_LOW_READS) {
        step.battery.counting = false;
        step.power_off = true;
    }
    return step;
}
