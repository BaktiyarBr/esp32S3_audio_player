// The port of aka_screen_extra on the host. It shares the clock of the UI fake.
#pragma once

#include "aka_extra_priv.h"
#include "fake_ui.h"

typedef struct {
    int locks; // held now
    bool idle;
    bool sd_mounted;
    int battery_percent;
    unsigned sources;
    int minutes_to_full; // of the charge, -1: not known
    const char *mode;    // of the mode manager
    char posted[32]; // the last source selected
    int posts;
    int listening; // taps added and not removed
    aka_extra_levels_t levels;
} fake_extra_t;

extern fake_extra_t fake_extra;

void fake_extra_reset(void);
