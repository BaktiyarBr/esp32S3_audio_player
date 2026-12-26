// A fake MAX17048 behind the gauge read function.
#pragma once

#include "aka_power_priv.h"

typedef struct {
    bool silent; // no ACK
    uint16_t vcell;
    uint16_t soc;
    uint16_t crate;
} fake_gauge_t;

// Register values for a charge in percent and a rate in %/h.
fake_gauge_t fake_gauge(int soc_percent, float rate_percent_per_h);
fake_gauge_t fake_gauge_silent(void);
// The context is a fake_gauge_t.
esp_err_t fake_gauge_read(void *context, uint8_t reg, uint8_t out[2]);
