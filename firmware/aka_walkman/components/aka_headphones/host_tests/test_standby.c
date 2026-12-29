// The DAC keeps watching the jack over an idle power-down: when it may be taken
// for "same headphones", and when not.
#include <string.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "../aka_pm/aka_pm_priv.h"
#include "aka_hp_standby.h"
#include "aka_hp_wake.h"
#include "aka_shutdown.h"
#include "unity.h"

#define DETECT_SETUP 0xEA
#define UNPLUGGED_FLAG 0x20

esp_err_t __wrap_aka_pm_dac_down(void);
esp_err_t __wrap_aka_pm_dac_up(void);
esp_err_t __wrap_aka_cs43131_power_down(void);

cs43131_state_t cs43131_state;

static struct {
    bool rail;
    bool down;       // aka_pm's own note
    bool jack;       // headphones are in
    bool flag;       // sticky: something came out
    uint8_t setup;   // CS_REG_HP_DETECT
    bool mute_fails;
    int power_downs; // real ones: rail off
    int wakes;
    bool same;       // what the last wake was told
    bool task_busy;  // it has not looked at the jack for a while
    int locked;
} fake;

void aka_cs43131_port_lock(void)
{
    fake.locked++;
}
void aka_cs43131_port_unlock(void)
{
    fake.locked--;
}
void aka_cs43131_port_delay_ms(uint32_t ms)
{
    (void)ms;
}
esp_err_t aka_cs43131_port_set_reset(bool asserted)
{
    (void)asserted;
    return ESP_OK;
}
esp_err_t aka_cs43131_port_set_rail(bool on)
{
    fake.rail = on;
    return ESP_OK;
}

esp_err_t cs43131_write_mute(bool mute)
{
    (void)mute;
    return fake.mute_fails ? ESP_FAIL : ESP_OK;
}
esp_err_t cs43131_output_stop(void)
{
    return ESP_OK;
}
esp_err_t cs43131_use_rc_clock(void)
{
    return ESP_OK;
}
esp_err_t cs43131_write_list(const cs43131_reg_t *list, size_t count)
{
    (void)list;
    (void)count;
    return ESP_OK;
}

esp_err_t cs43131_read(uint32_t reg, uint8_t *value)
{
    TEST_ASSERT_TRUE_MESSAGE(fake.rail, "read from a DAC without power");
    if (reg == CS_REG_HP_DETECT) {
        *value = fake.setup;
    } else {
        TEST_ASSERT_EQUAL(CS_REG_INT_STATUS_1, reg);
        *value = fake.flag ? UNPLUGGED_FLAG : 0;
        fake.flag = false; // read to clear
    }
    return ESP_OK;
}

esp_err_t cs43131_read_hp(bool *present, uint8_t *status)
{
    *present = fake.jack;
    *status = 0;
    return ESP_OK;
}

// The driver's power-down: the rail goes off.
esp_err_t __real_aka_cs43131_power_down(void)
{
    fake.power_downs++;
    fake.rail = false;
    fake.setup = 0;
    cs43131_state = (cs43131_state_t){0};
    return ESP_OK;
}

// As aka_pm: notes it, then powers down.
esp_err_t __real_aka_pm_dac_down(void)
{
    fake.down = true;
    return __wrap_aka_cs43131_power_down();
}

esp_err_t __real_aka_pm_dac_up(void)
{
    if (fake.down && !cs43131_state.on) { // init: rail on, chip reset
        fake.rail = true;
        fake.flag = false;
        fake.setup = DETECT_SETUP;
        cs43131_state = (cs43131_state_t){.on = true};
    }
    fake.down = false;
    return ESP_OK;
}

bool aka_pm_dac_is_down(void)
{
    return fake.down && !cs43131_state.on;
}

bool aka_hp_task_wake_busy(void)
{
    return false;
}
bool aka_hp_task_wake_begin(void)
{
    return true;
}
void aka_hp_task_wake_end(void) {}
void aka_hp_task_wake(bool same_plug)
{
    fake.wakes++;
    fake.same = same_plug;
}

bool aka_hp_task_polled_lately(void)
{
    return !fake.task_busy;
}

void aka_shutdown_register(aka_shutdown_t *node)
{
    (void)node;
}

static void sleep_and(bool headphones_known)
{
    aka_hp_standby_plugged(headphones_known);
    TEST_ASSERT_EQUAL(ESP_OK, __wrap_aka_pm_dac_down());
    TEST_ASSERT_FALSE(cs43131_state.on); // off to everybody else
}

static void wake(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, __wrap_aka_pm_dac_up());
}

void setUp(void)
{
    // Forget a standby of the test before.
    (void)aka_hp_standby_off();
    memset(&fake, 0, sizeof(fake));
    fake.rail = true;
    fake.jack = true;
    fake.setup = DETECT_SETUP;
    cs43131_state = (cs43131_state_t){.on = true, .output_on = true};
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL(0, fake.locked);
}

static void test_headphones_in_keep_the_rail_on(void)
{
    fake.flag = true; // from long ago
    sleep_and(true);
    TEST_ASSERT_TRUE(fake.rail);
    TEST_ASSERT_EQUAL(0, fake.power_downs);
    wake();
    TEST_ASSERT_EQUAL(1, fake.wakes);
    TEST_ASSERT_TRUE(fake.same);
}

static void test_an_unplug_while_down_is_seen(void)
{
    sleep_and(true);
    fake.flag = true; // out, and something in again
    wake();
    TEST_ASSERT_FALSE(fake.same);
}

static void test_an_empty_jack_at_wake_is_not_the_same(void)
{
    sleep_and(true);
    fake.jack = false;
    wake();
    TEST_ASSERT_FALSE(fake.same);
}

static void test_a_chip_that_lost_its_setup_proves_nothing(void)
{
    sleep_and(true);
    fake.setup = 0x04; // reset value: it lost power meanwhile
    wake();
    TEST_ASSERT_FALSE(fake.same);
}

static void test_without_headphones_the_rail_goes_off(void)
{
    sleep_and(false);
    TEST_ASSERT_FALSE(fake.rail);
    TEST_ASSERT_EQUAL(1, fake.power_downs);
    wake();
    TEST_ASSERT_EQUAL(1, fake.wakes);
    TEST_ASSERT_FALSE(fake.same);
}

static void test_pulled_just_before_the_power_down(void)
{
    fake.jack = false; // the task has not seen it yet
    sleep_and(true);
    TEST_ASSERT_FALSE(fake.rail);
}

static void test_a_busy_task_is_not_taken_at_its_word(void)
{
    fake.task_busy = true; // the headphones may have been swapped unseen
    fake.flag = true;
    sleep_and(true);
    TEST_ASSERT_FALSE(fake.rail);
    wake();
    TEST_ASSERT_FALSE(fake.same);
}

static void test_a_failed_standby_powers_down(void)
{
    fake.mute_fails = true;
    sleep_and(true);
    TEST_ASSERT_FALSE(fake.rail);
}

static void test_dac_off_means_off(void)
{
    aka_hp_standby_plugged(true);
    TEST_ASSERT_EQUAL(ESP_OK, __wrap_aka_cs43131_power_down()); // not from aka_pm
    TEST_ASSERT_FALSE(fake.rail);
}

static void test_the_shutdown_cuts_the_standby(void)
{
    sleep_and(true);
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_standby_off());
    TEST_ASSERT_FALSE(fake.rail);
}

static void test_a_dac_that_was_up_is_no_wake(void)
{
    wake();
    TEST_ASSERT_EQUAL(0, fake.wakes);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_headphones_in_keep_the_rail_on);
    RUN_TEST(test_an_unplug_while_down_is_seen);
    RUN_TEST(test_an_empty_jack_at_wake_is_not_the_same);
    RUN_TEST(test_a_chip_that_lost_its_setup_proves_nothing);
    RUN_TEST(test_without_headphones_the_rail_goes_off);
    RUN_TEST(test_pulled_just_before_the_power_down);
    RUN_TEST(test_a_busy_task_is_not_taken_at_its_word);
    RUN_TEST(test_a_failed_standby_powers_down);
    RUN_TEST(test_dac_off_means_off);
    RUN_TEST(test_the_shutdown_cuts_the_standby);
    RUN_TEST(test_a_dac_that_was_up_is_no_wake);
    return UNITY_END();
}
