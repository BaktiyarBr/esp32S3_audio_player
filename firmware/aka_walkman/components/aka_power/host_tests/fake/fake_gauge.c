#include "fake_gauge.h"

#include <math.h>

#include "unity.h"

#define VCELL_3800_MV 48640 // 3800 * 64 / 5

fake_gauge_t fake_gauge(int soc_percent, float rate_percent_per_h)
{
    return (fake_gauge_t){
        .vcell = VCELL_3800_MV,
        .soc = (uint16_t)(soc_percent * 256),
        .crate = (uint16_t)(int16_t)lroundf(rate_percent_per_h / 0.208f),
    };
}

fake_gauge_t fake_gauge_silent(void)
{
    return (fake_gauge_t){.silent = true};
}

esp_err_t fake_gauge_read(void *context, uint8_t reg, uint8_t out[2])
{
    fake_gauge_t *gauge = context;
    if (gauge->silent) {
        return ESP_ERR_TIMEOUT;
    }
    uint16_t value = 0;
    switch (reg) {
    case 0x02: value = gauge->vcell; break;
    case 0x04: value = gauge->soc; break;
    case 0x16: value = gauge->crate; break;
    default: TEST_FAIL_MESSAGE("unexpected register");
    }
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)(value & 0xff);
    return ESP_OK;
}
