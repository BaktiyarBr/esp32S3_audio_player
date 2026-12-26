// Power hardware: the power key, the KILL line, the fuel gauge and the charge
// state. This component alone owns PIN_PWR_INT and PIN_KILL.
//
// The encoder knob is the power button and the encoder push, both seen through
// the LTC2954 power controller. Presses arrive as AKA_EVENT_PWR_KEY_DOWN and
// AKA_EVENT_PWR_KEY_UP (with the hold time). Holding the knob for
// AKA_POWER_HOLD_OFF_MS shuts down and powers off.
//
// Hardware fallback: after about 6.5 s of holding the knob the LTC2954 cuts the
// power by itself (C4 = 1 uF on its PDT pin), whatever the firmware does. No
// shutdown handler runs in that case unless the firmware already ran them.
//
// The gauge is read every 5 s; a change of the charge state posts
// AKA_EVENT_CHARGE_CHANGED, and AKA_EVENT_BATT_LOW and
// AKA_EVENT_BATT_CRITICAL are posted once per crossing. The first reading is
// taken after every module below priority AKA_POWER_MONITOR_PRIORITY has
// initialised, so that their handlers get its events. Before it,
// aka_power_status() reports AKA_SOC_UNKNOWN and AKA_CHARGE_UNKNOWN: register
// the handler first, then read the status.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_events.h"
#include "esp_err.h"

#define AKA_POWER_HOLD_OFF_MS 3000
#define AKA_POWER_MONITOR_PRIORITY 890

typedef struct {
    int8_t soc_percent;       // 0..100, or AKA_SOC_UNKNOWN
    uint16_t millivolts;      // 0 when unknown
    float rate_percent_per_h; // negative while discharging, 0 when unknown
    aka_charge_state_t state;
} aka_power_status_t;

// The last reading. Never touches the I2C bus; safe from any task.
aka_power_status_t aka_power_status(void);

// Runs the shutdown handlers, then drives KILL low, which cuts the power. With
// dry_run the handlers run but KILL is not touched. On external power the board
// stays on after the cut and this returns. Must not be called from a shutdown
// handler.
esp_err_t aka_power_off(bool dry_run);
