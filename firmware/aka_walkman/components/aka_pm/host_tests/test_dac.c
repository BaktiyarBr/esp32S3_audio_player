// Powering the DAC down and up: it must never come back louder.
#include <math.h>

#include "aka_dsp.h"
#include "aka_pm_priv.h"
#include "unity.h"

#define QUIET_DB (-60.0f)

// The fake driver. Init comes up at -30 dB, high gain, as the real one does.
static aka_pm_dac_snapshot_t dac;
static int dsp_volume;
static esp_err_t volume_result;
static int main_task, other_task;
static void *current_task;
static uint32_t clock_ms = 1000;

// The pm task, on the other side of the DAC lock: it looks while the DAC is
// being brought up, and gets the lock when that is over.
static bool pm_looks_during_init;
static bool pm_waits_for_the_lock;

// What dac_down_if_idle() in aka_pm_task.c asks, with the `now` of its tick.
static bool pm_finds_it_idle(uint32_t tick_now)
{
    return !aka_pm_dac_is_down() && tick_now - aka_pm_dac_used_ms() >= AKA_PM_DAC_OFF_MS;
}

esp_err_t __real_aka_cs43131_set_volume_db(float db);
esp_err_t __real_aka_cs43131_set_gain(aka_cs43131_gain_t profile);

esp_err_t __real_aka_cs43131_set_volume_db(float db)
{
    if (!dac.on) {
        return ESP_ERR_INVALID_STATE;
    }
    if (volume_result == ESP_OK) {
        dac.volume_steps = (uint8_t)lroundf(-db * 2.0f);
    }
    return volume_result;
}

esp_err_t aka_cs43131_init(void)
{
    dac = (aka_pm_dac_snapshot_t){.on = true, .volume_steps = 60, .gain = AKA_CS43131_GAIN_HIGH};
    // aka_dsp restores its volume through the wrap.
    (void)aka_pm_dac_set_volume_db(aka_dsp_volume_db(dsp_volume));
    if (pm_looks_during_init) {
        pm_looks_during_init = false;
        pm_waits_for_the_lock = pm_finds_it_idle(clock_ms);
    }
    return ESP_OK;
}

esp_err_t aka_cs43131_power_down(void)
{
    dac = (aka_pm_dac_snapshot_t){0};
    return ESP_OK;
}

esp_err_t __real_aka_cs43131_set_gain(aka_cs43131_gain_t profile)
{
    dac.gain = profile;
    return ESP_OK;
}

esp_err_t aka_cs43131_set_dop(bool dop)
{
    dac.dop = dop;
    return ESP_OK;
}

int aka_dsp_volume(void)
{
    return dsp_volume;
}

void aka_pm_port_dac_lock(void) {}
void aka_pm_port_dac_unlock(void)
{
    if (pm_waits_for_the_lock) {
        pm_waits_for_the_lock = false;
        (void)aka_pm_dac_down();
    }
}
void *aka_pm_port_task(void) { return current_task; }
uint32_t aka_pm_port_now_ms(void) { return clock_ms; }
aka_pm_dac_snapshot_t aka_pm_port_dac_snapshot(void) { return dac; }

// As aka_dsp does it.
static void choose_volume(int volume)
{
    current_task = &other_task;
    if (aka_pm_dac_set_volume_db(aka_dsp_volume_db(volume)) == ESP_OK) {
        dsp_volume = volume;
    }
    current_task = &main_task;
}

void setUp(void)
{
    volume_result = ESP_OK;
    current_task = &main_task;
    pm_looks_during_init = false;
    pm_waits_for_the_lock = false;
    aka_pm_dac_output(false, 0);
    aka_pm_dac_set_cap(AKA_CS43131_VOLUME_MAX_DB);
    dsp_volume = 15;
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up()); // whatever the last test left
    clock_ms += AKA_PM_DAC_OFF_MS;              // and it has been idle since
    dac = (aka_pm_dac_snapshot_t){.on = true, .volume_steps = 120, .gain = AKA_CS43131_GAIN_LOW,
                                  .dop = true};
}

void tearDown(void)
{
    volume_result = ESP_OK;
}

static void test_volume_gain_and_dop_come_back(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    TEST_ASSERT_TRUE(aka_pm_dac_is_down());
    TEST_ASSERT_FALSE(dac.on);
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_TRUE(dac.on);
    TEST_ASSERT_EQUAL(120, dac.volume_steps); // -60 dB, not the -30 dB of init
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, dac.gain);
    TEST_ASSERT_TRUE(dac.dop);
}

static void test_a_volume_chosen_while_down_is_kept(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    choose_volume(10);
    TEST_ASSERT_EQUAL(10, dsp_volume);
    TEST_ASSERT_FALSE(dac.on);
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_EQUAL((int)lroundf(-aka_dsp_volume_db(10) * 2.0f), dac.volume_steps);
}

static void test_it_stays_off_if_the_volume_cannot_be_set(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    volume_result = ESP_FAIL;
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_pm_dac_up());
    TEST_ASSERT_FALSE(dac.on);
    TEST_ASSERT_TRUE(aka_pm_dac_is_down());
    volume_result = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_EQUAL(120, dac.volume_steps);
}

static void test_not_while_audio_is_put_out(void)
{
    aka_pm_dac_output(true, 0);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_pm_dac_down());
    TEST_ASSERT_TRUE(dac.on);
}

static void test_a_dac_that_is_off_already_is_left_alone(void)
{
    dac.on = false;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_pm_dac_down());
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_FALSE(dac.on);
}

static void test_the_battery_limit_only_lowers(void)
{
    aka_pm_dac_set_cap(QUIET_DB - 10.0f);
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_set_volume_db(-10.0f));
    TEST_ASSERT_EQUAL(140, dac.volume_steps);
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_set_volume_db(-75.0f));
    TEST_ASSERT_EQUAL(150, dac.volume_steps);
    dac.volume_steps = 120;
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_EQUAL(140, dac.volume_steps);
}

// An alarm, or a DSD file: the DAC is asked for before any output runs.
static void test_a_dac_that_is_coming_up_is_not_switched_off(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    clock_ms += AKA_PM_DAC_OFF_MS;
    pm_looks_during_init = true;
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_TRUE(dac.on);
    TEST_ASSERT_FALSE(aka_pm_dac_is_down());
}

// The tick read the clock before the power-up and the DAC's last use after it:
// the difference wraps round to a very long time.
static void test_a_tick_older_than_the_power_up_does_not_switch_it_off(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    const uint32_t tick_now = clock_ms;
    clock_ms += 50;
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    TEST_ASSERT_TRUE(pm_finds_it_idle(tick_now)); // so it will ask
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_pm_dac_down());
    TEST_ASSERT_TRUE(dac.on);
}

static void test_it_goes_off_once_it_has_been_idle(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_up());
    clock_ms += AKA_PM_DAC_OFF_MS - 1;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, aka_pm_dac_down());
    TEST_ASSERT_TRUE(dac.on);
    clock_ms += 1;
    TEST_ASSERT_EQUAL(ESP_OK, aka_pm_dac_down());
    TEST_ASSERT_FALSE(dac.on);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_volume_gain_and_dop_come_back);
    RUN_TEST(test_a_volume_chosen_while_down_is_kept);
    RUN_TEST(test_it_stays_off_if_the_volume_cannot_be_set);
    RUN_TEST(test_not_while_audio_is_put_out);
    RUN_TEST(test_a_dac_that_is_off_already_is_left_alone);
    RUN_TEST(test_the_battery_limit_only_lowers);
    RUN_TEST(test_a_dac_that_is_coming_up_is_not_switched_off);
    RUN_TEST(test_a_tick_older_than_the_power_up_does_not_switch_it_off);
    RUN_TEST(test_it_goes_off_once_it_has_been_idle);
    return UNITY_END();
}
