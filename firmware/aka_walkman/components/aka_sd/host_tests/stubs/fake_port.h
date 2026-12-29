// A fake card behind aka_sd_port.h. Tests set `fake_card` and read the counters.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    bool inserted;
    bool four_bit_broken; // answers in 1-bit only
    bool init_times_out;  // answers the probe but not the card init
    uint32_t max_clean_khz; // above this the data is corrupted; 0: no limit
    esp_err_t fs_result;
    bool exfat;
} fake_card_t;

typedef struct {
    char opens[128]; // "<width>@<khz> " per attempt
    int closes;
    int flushes;
    int quiet; // nesting of aka_sd_port_quiet
    int locked;
} fake_calls_t;

extern fake_card_t fake_card;
extern fake_calls_t fake_calls;

void fake_port_reset(void);
