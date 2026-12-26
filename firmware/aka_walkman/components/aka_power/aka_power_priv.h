// Internal pieces of aka_power. The key, gauge, battery, monitor and power-off
// code is plain C and tested on the host; it reaches the hardware only through
// the aka_power_port_* functions and the read function it is given.
#pragma once

#include <stddef.h>

#include "aka_power.h"

// Power key (aka_power_key.c)

#define AKA_POWER_NO_DEADLINE UINT32_MAX

typedef struct {
    bool pressed;
    bool boot_press; // the press that switched on, ignored until its release
    bool off_sent;
    uint32_t down_ms;
} aka_power_key_t;

// pin_low: the level at boot. PIN_PWR_INT is low while the knob is pressed.
aka_power_key_t aka_power_key_init(bool pin_low);

// Takes the current level and time: posts the key events and, once the knob has
// been held for AKA_POWER_HOLD_OFF_MS, powers off.
aka_power_key_t aka_power_key_update(aka_power_key_t key, bool pin_low, uint32_t now_ms);

// Time until aka_power_key_update() must run even without a pin change.
uint32_t aka_power_key_wait_ms(aka_power_key_t key, uint32_t now_ms);

// Fuel gauge (aka_power_gauge.c)

#define AKA_POWER_GAUGE_ADDRESS 0x36

// Reads one 16-bit register, most significant byte first.
typedef esp_err_t (*aka_power_read_fn)(void *context, uint8_t reg, uint8_t out[2]);

typedef struct {
    bool valid; // false: the gauge did not answer
    uint8_t soc_percent;
    uint16_t millivolts;
    float rate_percent_per_h;
} aka_power_sample_t;

aka_power_sample_t aka_power_gauge_read(aka_power_read_fn read, void *context);

// Charge state and battery thresholds (aka_power_battery.c)

typedef struct {
    aka_power_status_t status;
    uint8_t rising_reads; // reads in a row with a charging rate
    bool low_sent;
    bool critical_sent;
    bool missing;
} aka_power_battery_t;

typedef struct {
    aka_power_battery_t battery;
    bool charge_changed;
    bool low;
    bool critical;
    bool gauge_lost; // the gauge stopped answering with this sample
} aka_power_battery_step_t;

aka_power_battery_t aka_power_battery_init(void);
aka_power_battery_step_t aka_power_battery_update(aka_power_battery_t battery,
                                                  aka_power_sample_t sample);

// One reading: read, update, log and post (aka_power_monitor.c).
aka_power_battery_t aka_power_monitor_poll(aka_power_battery_t battery, aka_power_read_fn read,
                                           void *context);

// Hardware (aka_power_hw.c, faked by the host tests)

void aka_power_port_post(aka_event_id_t id, const void *payload, size_t size);
// Drives KILL low.
esp_err_t aka_power_port_cut(void);
