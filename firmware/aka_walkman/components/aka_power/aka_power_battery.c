// Charge state and battery thresholds from the gauge readings. The charger
// cannot be asked: it has no I2C, its status pins are unconnected and VBUS is
// not sensed. Plain C, tested on the host.
#include "aka_power_priv.h"

#define CHARGING_RATE_PERCENT_PER_H 1.0f
#define CHARGING_READS 2
#define FULL_SOC_PERCENT 98
#define FULL_RATE_PERCENT_PER_H 1.0f // either direction

#define LOW_SOC_PERCENT 10
#define CRITICAL_SOC_PERCENT 3
#define HYSTERESIS_PERCENT 2

static aka_power_status_t unknown_status(void)
{
    return (aka_power_status_t){.soc_percent = AKA_SOC_UNKNOWN, .state = AKA_CHARGE_UNKNOWN};
}

static aka_charge_state_t charge_state(aka_power_sample_t sample, uint8_t rising_reads)
{
    if (sample.soc_percent >= FULL_SOC_PERCENT &&
        sample.rate_percent_per_h >= -FULL_RATE_PERCENT_PER_H &&
        sample.rate_percent_per_h <= FULL_RATE_PERCENT_PER_H) {
        return AKA_CHARGE_FULL;
    }
    return rising_reads >= CHARGING_READS ? AKA_CHARGE_CHARGING : AKA_CHARGE_DISCHARGING;
}

// True once when soc falls to the threshold; again only after it has risen more
// than the hysteresis above it.
static bool crossed(uint8_t soc, uint8_t threshold, bool *sent)
{
    if (soc > threshold + HYSTERESIS_PERCENT) {
        *sent = false;
    }
    if (*sent || soc > threshold) {
        return false;
    }
    *sent = true;
    return true;
}

aka_power_battery_t aka_power_battery_init(void)
{
    return (aka_power_battery_t){.status = unknown_status()};
}

aka_power_battery_step_t aka_power_battery_update(aka_power_battery_t battery,
                                                  aka_power_sample_t sample)
{
    aka_power_battery_step_t step = {.battery = battery};
    aka_power_battery_t *next = &step.battery;

    if (!sample.valid) {
        step.gauge_lost = !battery.missing;
        next->missing = true;
        next->rising_reads = 0;
        next->status = unknown_status();
    } else {
        const bool rising = sample.rate_percent_per_h >= CHARGING_RATE_PERCENT_PER_H;
        next->missing = false;
        if (!rising) {
            next->rising_reads = 0;
        } else if (battery.rising_reads < CHARGING_READS) {
            next->rising_reads = battery.rising_reads + 1;
        }
        next->status = (aka_power_status_t){
            .soc_percent = (int8_t)sample.soc_percent,
            .millivolts = sample.millivolts,
            .rate_percent_per_h = sample.rate_percent_per_h,
            .state = charge_state(sample, next->rising_reads),
        };
        step.low = crossed(sample.soc_percent, LOW_SOC_PERCENT, &next->low_sent);
        step.critical = crossed(sample.soc_percent, CRITICAL_SOC_PERCENT, &next->critical_sent);
    }
    step.charge_changed = next->status.state != battery.status.state;
    return step;
}
