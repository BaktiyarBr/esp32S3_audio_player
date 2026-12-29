// Fake hardware of aka_power for the host tests: records the posted events and
// the KILL cuts.
#pragma once

#include "aka_power_priv.h"

#define FAKE_MAX_EVENTS 16

typedef struct {
    aka_event_id_t id;
    union {
        aka_event_pwr_key_t key;
        aka_event_batt_t batt;
        aka_event_charge_t charge;
    } payload;
} fake_event_t;

void fake_port_reset(void);
int fake_event_count(void);
fake_event_t fake_event(int index);
int fake_cut_count(void);
