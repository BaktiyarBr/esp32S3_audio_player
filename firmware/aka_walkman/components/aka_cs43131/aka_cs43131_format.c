// Clocking, serial port format and the headphone power sequences. 48 kHz rates
// run from the 24.576 MHz crystal, 44.1 kHz rates from the PLL at 22.5792 MHz
// (datasheet table 4-4). The DAC is clock master.
#include <stddef.h>

#include "aka_cs43131_port.h"
#include "aka_cs43131_priv.h"
#include "esp_log.h"

#define XTAL_HZ 24576000
#define PLL_HZ 22579200
#define CHANNELS 2
#define SLOT_BITS 32
#define RATE_DOP128 352800 // 32-bit slots would exceed the I2S slave limit
#define DOP128_SLOT_BITS 24
#define DOP128_SAMPLE_BITS 24

#define CLOCK_MCLK_22M 0x04 // CS_REG_CLOCKING: MCLK is 22.5792 MHz
#define CLOCK_SRC_XTAL 0x00
#define CLOCK_SRC_PLL 0x01
#define CLOCK_SRC_RC 0x02
#define CLOCK_SWITCH_US 300 // at least 150 us after changing the source

#define ASP_MASTER_I2S_POLARITY 0x1C
#define ASP_FRAME_I2S 0x0A
#define ASP_CH1_ENABLE 0x04
#define ASP_CH2_ENABLE_HIGH_PHASE 0x0C
#define XSP_SIZE_DEFAULT 0x04 // unused port, reset value
#define PAD_ASP_DRIVEN 0x02
#define PAD_ASP_HIZ 0x03

// CS_REG_SCLK_SLEW: the default drive is for bit clocks up to 12.288 MHz.
#define SCLK_SLOW_MAX_HZ 12288000
#define SCLK_SLEW_SLOW 0x2A // reset value
#define SCLK_SLEW_FAST 0x26

#define POP_FREE_1_ON 0x99
#define POP_FREE_2_ON 0x20
#define HP_POWER_UP_MS 12

static const char *TAG = "cs43131";

typedef struct {
    int rate;
    uint8_t code; // CS_REG_SPRATE
    bool pll;
} rate_t;

static const rate_t RATES[] = {
    {44100, 1, true},  {48000, 2, false},  {88200, 3, true},       {96000, 4, false},
    {176400, 5, true}, {192000, 6, false}, {RATE_DOP128, 7, true},
};

static const rate_t *find_rate(int rate)
{
    for (size_t i = 0; i < sizeof(RATES) / sizeof(RATES[0]); i++) {
        if (RATES[i].rate == rate) {
            return &RATES[i];
        }
    }
    return NULL;
}

bool cs43131_format_supported(int rate, int bits)
{
    if (find_rate(rate) == NULL) {
        return false;
    }
    if (rate == RATE_DOP128) {
        return bits == DOP128_SAMPLE_BITS;
    }
    return bits == 16 || bits == 24 || bits == 32;
}

static uint32_t common_divisor(uint32_t a, uint32_t b)
{
    while (b != 0) {
        uint32_t rest = a % b;
        a = b;
        b = rest;
    }
    return a;
}

static esp_err_t start_pll(void)
{
    // 24.576 MHz / 8 * 73.5 / 10 (500/512 mode off) = 22.5792 MHz
    const cs43131_reg_t setup[] = {
        {CS_REG_PLL_REF_PREDIV, 0x03}, {CS_REG_PLL_OUT_DIV, 0x0A},  {CS_REG_PLL_FRAC_0, 0x00},
        {CS_REG_PLL_FRAC_1, 0x00},     {CS_REG_PLL_FRAC_2, 0x80},   {CS_REG_PLL_DIV_INT, 0x49},
        {CS_REG_PLL_MODE, 0x03},       {CS_REG_PLL_CAL_RATIO, 118},
    };
    uint8_t stale = 0;
    esp_err_t err = cs43131_pdn(0, CS_PDN_PLL);
    if (err == ESP_OK) {
        err = cs43131_write_list(setup, sizeof(setup) / sizeof(setup[0]));
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_INT_STATUS_1, &stale);
    }
    if (err == ESP_OK) {
        err = cs43131_write(CS_REG_PLL_START, 0x01);
    }
    if (err == ESP_OK) {
        // Never switch to a dead clock.
        err = cs43131_wait_status(CS_INT1_PLL_READY, CS_INT1_PLL_ERROR);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "pll did not lock rc=%s", esp_err_to_name(err));
        }
    }
    return err;
}

static esp_err_t switch_clock(uint8_t mclk_frequency, uint8_t source)
{
    esp_err_t err = cs43131_write(CS_REG_CLOCKING, (uint8_t)(mclk_frequency | source));
    aka_cs43131_port_delay_us(CLOCK_SWITCH_US);
    return err;
}

esp_err_t cs43131_use_rc_clock(void)
{
    uint8_t frequency = cs43131_state.pll ? CLOCK_MCLK_22M : 0;
    return switch_clock(frequency, CLOCK_SRC_RC);
}

static esp_err_t select_mclk(bool pll)
{
    uint8_t frequency = pll ? CLOCK_MCLK_22M : 0;
    // The internal RC oscillator runs the chip while the PLL changes.
    esp_err_t err = switch_clock(frequency, CLOCK_SRC_RC);
    if (err == ESP_OK) {
        err = cs43131_write(CS_REG_PLL_START, 0x00);
    }
    if (err == ESP_OK) {
        err = pll ? start_pll() : cs43131_pdn(CS_PDN_PLL, 0);
    }
    if (err == ESP_OK) {
        err = switch_clock(frequency, pll ? CLOCK_SRC_PLL : CLOCK_SRC_XTAL);
    }
    return err;
}

static uint8_t sample_size_code(int bits) // CS_REG_SPSIZE, ASP field
{
    return bits == 16 ? 2 : bits == 24 ? 1 : 0;
}

static uint8_t channel_size_code(int bits) // CS_REG_ASP_CHn_SIZE
{
    return bits == 16 ? 1 : bits == 24 ? 2 : 3;
}

static esp_err_t configure_serial_port(const rate_t *rate, int bits)
{
    uint32_t slot = rate->rate == RATE_DOP128 ? DOP128_SLOT_BITS : SLOT_BITS;
    uint32_t sclk = (uint32_t)rate->rate * slot * CHANNELS;
    uint32_t mclk = rate->pll ? PLL_HZ : XTAL_HZ;
    uint32_t divisor = common_divisor(mclk, sclk);
    uint32_t n = sclk / divisor; // SCLK = MCLK * n / m
    uint32_t m = mclk / divisor;
    uint32_t period = slot * CHANNELS - 1;
    uint32_t high = slot - 1;
    uint8_t size = channel_size_code(bits);
    const cs43131_reg_t port[] = {
        {CS_REG_SCLK_SLEW, sclk > SCLK_SLOW_MAX_HZ ? SCLK_SLEW_FAST : SCLK_SLEW_SLOW},
        {CS_REG_SPRATE, rate->code},
        {CS_REG_SPSIZE, (uint8_t)(XSP_SIZE_DEFAULT | sample_size_code(bits))},
        {CS_REG_ASP_N_LSB, (uint8_t)n},
        {CS_REG_ASP_N_MSB, (uint8_t)(n >> 8)},
        {CS_REG_ASP_M_LSB, (uint8_t)m},
        {CS_REG_ASP_M_MSB, (uint8_t)(m >> 8)},
        {CS_REG_ASP_LCHI_LSB, (uint8_t)high},
        {CS_REG_ASP_LCHI_MSB, 0},
        {CS_REG_ASP_LCPR_LSB, (uint8_t)period},
        {CS_REG_ASP_LCPR_MSB, 0},
        {CS_REG_ASP_CLOCK, ASP_MASTER_I2S_POLARITY},
        {CS_REG_ASP_FRAME, ASP_FRAME_I2S},
        {CS_REG_ASP_CH1_LOC, 0},
        {CS_REG_ASP_CH2_LOC, 0},
        {CS_REG_ASP_CH1_SIZE, (uint8_t)(ASP_CH1_ENABLE | size)},
        {CS_REG_ASP_CH2_SIZE, (uint8_t)(ASP_CH2_ENABLE_HIGH_PHASE | size)},
    };
    return cs43131_write_list(port, sizeof(port) / sizeof(port[0]));
}

esp_err_t cs43131_apply_format(int rate, int bits)
{
    const rate_t *entry = find_rate(rate);
    if (entry == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    cs43131_state.rate = 0; // unknown until every step has worked
    esp_err_t err = select_mclk(entry->pll);
    if (err == ESP_OK) {
        err = configure_serial_port(entry, bits);
    }
    if (err != ESP_OK) {
        return err;
    }
    cs43131_state.rate = rate;
    cs43131_state.bits = bits;
    cs43131_state.pll = entry->pll;
    // The DSD speed follows the rate.
    return cs43131_state.dop ? cs43131_write_dsd_path() : ESP_OK;
}

// Pop-free power-up, datasheet example 5-5.
esp_err_t cs43131_output_start(void)
{
    if (cs43131_state.rate == 0) {
        return ESP_ERR_INVALID_STATE; // the last format change failed
    }
    // Set first: after a partial power-up a later stop must still run.
    cs43131_state.output_on = true;
    cs43131_state.output_ready = false;
    const cs43131_reg_t prepare[] = {
        {CS_REG_PAD_CFG, PAD_ASP_DRIVEN},
        {CS_REG_POP_FREE_1, POP_FREE_1_ON},
        {CS_REG_POP_FREE_2, POP_FREE_2_ON},
    };
    const cs43131_reg_t restore[] = {
        {CS_REG_POP_FREE_2, 0x00},
        {CS_REG_POP_FREE_1, 0x00},
    };
    uint8_t stale = 0;
    esp_err_t err = cs43131_write_list(prepare, sizeof(prepare) / sizeof(prepare[0]));
    if (err == ESP_OK) {
        err = cs43131_pdn(0, CS_PDN_ASP);
    }
    if (err == ESP_OK) {
        err = cs43131_pdn(0, CS_PDN_HP);
    }
    if (err == ESP_OK) {
        aka_cs43131_port_delay_ms(HP_POWER_UP_MS);
        err = cs43131_write_list(restore, sizeof(restore) / sizeof(restore[0]));
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_INT_STATUS_1, &stale);
    }
    if (err == ESP_OK) {
        err = cs43131_read(CS_REG_INT_STATUS_2, &stale);
    }
    cs43131_state.output_ready = err == ESP_OK;
    return err;
}

// PDN_DONE only follows a new power-down request, so there is nothing to ask for
// or wait for when an earlier stop or a failed start left the amplifier down.
static esp_err_t stop_amplifier(void)
{
    if (cs43131_state.pdn & CS_PDN_HP) {
        return ESP_OK;
    }
    uint8_t stale = 0;
    esp_err_t err = cs43131_read(CS_REG_INT_STATUS_1, &stale);
    if (err == ESP_OK) {
        err = cs43131_pdn(CS_PDN_HP, 0);
    }
    if (err == ESP_OK) {
        err = cs43131_wait_status(CS_INT1_PDN_DONE, 0);
    }
    return err;
}

// Datasheet example 5-3.
esp_err_t cs43131_output_stop(void)
{
    cs43131_state.output_ready = false;
    esp_err_t err = stop_amplifier();
    if (!(cs43131_state.pdn & CS_PDN_HP)) {
        return err; // the amplifier is still up: leave the serial port running
    }
    // The rest still runs if the amplifier never reports that it is done.
    esp_err_t port = cs43131_pdn(CS_PDN_ASP, 0);
    if (port == ESP_OK) {
        port = cs43131_write(CS_REG_PAD_CFG, PAD_ASP_HIZ);
    }
    if (err == ESP_OK) {
        err = port;
    }
    if (err == ESP_OK) {
        cs43131_state.output_on = false;
    }
    return err;
}
