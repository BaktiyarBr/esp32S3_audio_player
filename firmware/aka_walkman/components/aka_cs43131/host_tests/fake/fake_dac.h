// A CS43131 behind a fake I2C bus: the host version of the driver's port layer.
// It keeps the registers, records every write and pin change in order, and
// plays the status bits the driver waits for.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    FAKE_WRITE, // reg, value
    FAKE_RAIL,  // value: 1 = on
    FAKE_RESET, // value: 1 = asserted
} fake_kind_t;

typedef struct {
    fake_kind_t kind;
    uint32_t reg;
    uint8_t value;
} fake_event_t;

typedef struct {
    bool no_ack;
    uint8_t hp_status; // register 0xD0001
    float ohm_a;
    float ohm_b;
    uint8_t load_error; // error bits of 0xF0003 raised by a measurement
    bool pll_fails;
    bool pdn_done_lost; // the amplifier never reports that it is down
} fake_setup_t;

// Powers the fake off, forgets all writes and takes a new setup. Default:
// answers, plugged in, 33 and 31 ohm.
void fake_reset(fake_setup_t setup);
fake_setup_t fake_default_setup(void);
void fake_change_setup(fake_setup_t setup); // keeps registers and events
// The next write of `value` to `reg` fails like a broken I2C transfer, once.
void fake_fail_write(uint32_t reg, uint8_t value);

uint8_t fake_register(uint32_t reg);
bool fake_rail_on(void);
bool fake_reset_asserted(void);

int fake_event_count(void);
fake_event_t fake_event(int index);
// Index of the first matching write at or after `from`, or -1.
int fake_find_write(uint32_t reg, uint8_t value, int from);
// Index of the first write to `reg` at or after `from`, or -1.
int fake_find_register(uint32_t reg, int from);
// False if any write ever selected HV mode or the 1.73 V output level.
bool fake_hv_never_set(void);
