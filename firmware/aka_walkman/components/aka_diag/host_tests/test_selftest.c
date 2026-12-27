#include <string.h>

#include "aka_diag_priv.h"
#include "aka_power_priv.h"
#include "unity.h"

static struct {
    esp_err_t sd;
    esp_err_t dac;
    uint32_t dac_id;
    bool gauge_answers;
    esp_err_t lcd;
    esp_err_t psram;
} hw;

esp_err_t aka_diag_port_sd(void)
{
    return hw.sd;
}

esp_err_t aka_diag_port_dac_id(uint32_t *id)
{
    *id = hw.dac_id;
    return hw.dac;
}

// A MAX17048 at 3.9 V and 80 %, or one that does not acknowledge.
static esp_err_t fake_gauge(void *context, uint8_t reg, uint8_t bytes[2])
{
    (void)context;
    if (!hw.gauge_answers) {
        return ESP_ERR_TIMEOUT;
    }
    const uint16_t value = reg == 0x02 ? 49920 : reg == 0x04 ? 80 * 256 : 0;
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
    return ESP_OK;
}

aka_power_status_t aka_diag_port_power(void)
{
    const aka_power_sample_t sample = aka_power_gauge_read(fake_gauge, NULL);
    return aka_power_battery_update(aka_power_battery_init(), sample).battery.status;
}

esp_err_t aka_diag_port_lcd(void)
{
    return hw.lcd;
}

esp_err_t aka_diag_port_psram(void)
{
    return hw.psram;
}

void setUp(void)
{
    hw.sd = ESP_OK;
    hw.dac = ESP_OK;
    hw.dac_id = AKA_DIAG_DAC_ID;
    hw.gauge_answers = true;
    hw.lcd = ESP_OK;
    hw.psram = ESP_OK;
}

void tearDown(void)
{
}

static void assert_line(const char *expected, const char *code)
{
    const aka_diag_report_t report = aka_diag_selftest_run();
    char line[AKA_DIAG_LINE_BYTES];
    aka_diag_selftest_format(&report, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING(expected, line);
    if (code == NULL) {
        TEST_ASSERT_NULL(aka_diag_selftest_code(&report));
    } else {
        TEST_ASSERT_EQUAL_STRING(code, aka_diag_selftest_code(&report));
    }
}

static void test_all_good(void)
{
    assert_line("sd=ok dac=ok gauge=ok charger=ok lcd=ok psram=ok", NULL);
}

// E-7
static void test_no_battery_is_not_a_failure(void)
{
    hw.gauge_answers = false;
    assert_line("sd=ok dac=ok gauge=n/a charger=n/a lcd=ok psram=ok", NULL);
}

static void test_no_card(void)
{
    hw.sd = ESP_ERR_NOT_FOUND;
    assert_line("sd=FAIL:no card dac=ok gauge=ok charger=ok lcd=ok psram=ok", "E01");
}

static void test_foreign_card(void)
{
    hw.sd = ESP_ERR_NOT_SUPPORTED;
    assert_line("sd=FAIL:unsupported fs dac=ok gauge=ok charger=ok lcd=ok psram=ok", "E01");
}

static void test_dac_failures(void)
{
    hw.dac = ESP_ERR_INVALID_STATE;
    assert_line("sd=ok dac=FAIL:off gauge=ok charger=ok lcd=ok psram=ok", "E02");
    hw.dac = ESP_ERR_TIMEOUT;
    assert_line("sd=ok dac=FAIL:no answer gauge=ok charger=ok lcd=ok psram=ok", "E02");
    hw.dac = ESP_OK;
    hw.dac_id = 0x12345;
    assert_line("sd=ok dac=FAIL:wrong id gauge=ok charger=ok lcd=ok psram=ok", "E02");
}

static void test_display_and_psram(void)
{
    hw.lcd = ESP_ERR_INVALID_STATE;
    assert_line("sd=ok dac=ok gauge=ok charger=ok lcd=FAIL:not started psram=ok", "LCD");
    hw.lcd = ESP_OK;
    hw.psram = ESP_ERR_INVALID_RESPONSE;
    assert_line("sd=ok dac=ok gauge=ok charger=ok lcd=ok psram=FAIL:bit error", "PSRAM");
    hw.psram = ESP_ERR_NO_MEM;
    assert_line("sd=ok dac=ok gauge=ok charger=ok lcd=ok psram=n/a", NULL);
}

static void test_first_failure_names_the_screen(void)
{
    hw.sd = ESP_ERR_NOT_FOUND;
    hw.dac = ESP_ERR_INVALID_STATE;
    const aka_diag_report_t report = aka_diag_selftest_run();
    TEST_ASSERT_EQUAL_STRING("E01", aka_diag_selftest_code(&report));
}

static void test_short_buffer_is_terminated(void)
{
    const aka_diag_report_t report = aka_diag_selftest_run();
    char line[10];
    aka_diag_selftest_format(&report, line, sizeof(line));
    TEST_ASSERT_EQUAL_STRING("sd=ok dac", line);
}

#define WORDS 256

static bool keep(void *ctx, volatile uint32_t *words, size_t count)
{
    (void)ctx;
    (void)words;
    (void)count;
    return true;
}

// A data line stuck at zero: bit 17 of word 5 never holds a one.
static bool stuck_bit(void *ctx, volatile uint32_t *words, size_t count)
{
    (void)ctx;
    (void)count;
    words[5] &= ~(1u << 17);
    return true;
}

static bool no_sync(void *ctx, volatile uint32_t *words, size_t count)
{
    (void)ctx;
    (void)words;
    (void)count;
    return false;
}

static void test_walking_bit(void)
{
    static uint32_t words[WORDS];
    TEST_ASSERT_TRUE(aka_diag_walking_bit(words, WORDS, keep, NULL));
    TEST_ASSERT_FALSE(aka_diag_walking_bit(words, WORDS, stuck_bit, NULL));
    TEST_ASSERT_FALSE(aka_diag_walking_bit(words, WORDS, no_sync, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_all_good);
    RUN_TEST(test_no_battery_is_not_a_failure);
    RUN_TEST(test_no_card);
    RUN_TEST(test_foreign_card);
    RUN_TEST(test_dac_failures);
    RUN_TEST(test_display_and_psram);
    RUN_TEST(test_first_failure_names_the_screen);
    RUN_TEST(test_short_buffer_is_terminated);
    RUN_TEST(test_walking_bit);
    return UNITY_END();
}
