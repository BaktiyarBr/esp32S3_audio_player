// MAX17048 fuel gauge registers. Plain C, tested on the host.
#include "aka_power_priv.h"

#define REG_VCELL 0x02 // 78.125 uV per step
#define REG_SOC 0x04   // 1/256 % per step
#define REG_CRATE 0x16 // signed, 0.208 %/h per step

// 78.125 uV = 5/64 mV
#define VCELL_MV_NUMERATOR 5
#define VCELL_MV_DENOMINATOR 64
#define SOC_STEPS_PER_PERCENT 256
#define SOC_MAX_PERCENT 100
#define CRATE_PERCENT_PER_H_PER_STEP 0.208f

static bool read_word(aka_power_read_fn read, void *context, uint8_t reg, uint16_t *value)
{
    uint8_t bytes[2] = {0};
    if (read(context, reg, bytes) != ESP_OK) {
        return false;
    }
    *value = (uint16_t)((bytes[0] << 8) | bytes[1]);
    return true;
}

aka_power_sample_t aka_power_gauge_read(aka_power_read_fn read, void *context)
{
    const aka_power_sample_t no_answer = {.valid = false};
    uint16_t vcell = 0;
    uint16_t soc = 0;
    uint16_t crate = 0;
    if (!read_word(read, context, REG_VCELL, &vcell) ||
        !read_word(read, context, REG_SOC, &soc) ||
        !read_word(read, context, REG_CRATE, &crate)) {
        return no_answer;
    }
    // The gauge's estimate can run past 100 %.
    uint32_t percent = soc / SOC_STEPS_PER_PERCENT;
    if (percent > SOC_MAX_PERCENT) {
        percent = SOC_MAX_PERCENT;
    }
    return (aka_power_sample_t){
        .valid = true,
        .soc_percent = (uint8_t)percent,
        .millivolts = (uint16_t)((uint32_t)vcell * VCELL_MV_NUMERATOR / VCELL_MV_DENOMINATOR),
        .rate_percent_per_h = (float)(int16_t)crate * CRATE_PERCENT_PER_H_PER_STEP,
    };
}
