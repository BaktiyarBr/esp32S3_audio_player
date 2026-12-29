// The level gate under events in any order: nothing is ever audible above gain
// low and -30 dB after a power-up of the DAC unless the plug in the jack is the
// one that was measured. The real driver, gate, standby and plug logic run on a
// fake chip; the headphones task, aka_pm and the player are played here.
#include <stdio.h>
#include <string.h>

#include "../aka_cs43131/aka_cs43131_port.h"
#include "../aka_cs43131/aka_cs43131_priv.h"
#include "../aka_pm/aka_pm_priv.h"
#include "aka_hp_gate.h"
#include "aka_hp_logic.h"
#include "aka_hp_port.h"
#include "aka_hp_standby.h"
#include "aka_hp_wake.h"
#include "aka_shutdown.h"
#include "fake_dac.h"
#include "unity.h"

#define CAP_STEPS 60
#define VOL_SAFE_DB (-30.0f)
#define VOL_SAFE 30 // the same on the player's scale
#define PRESENT_STATUS 0x40
#define ABSENT_STATUS 0x20
#define UNPLUG_FLAG 0x20 // of CS_REG_INT_STATUS_1, sticky
#define SEQUENCES 20000
#define EVENTS 16

esp_err_t __real_cs43131_read(uint32_t reg, uint8_t *value);
esp_err_t __real_aka_cs43131_port_write(const uint8_t *data, size_t size);
esp_err_t __wrap_aka_pm_dac_down(void);
esp_err_t __wrap_aka_pm_dac_up(void);
esp_err_t __wrap_aka_cs43131_power_down(void);

static struct {
    int jack;     // which insertion is in, 0: none
    int inserted; // insertions so far
    float ohm;    // of it
    bool flag;    // the chip saw something come out
    int measured; // the insertion that was last measured
    bool proven;  // the level may be above the cap in this power session
    bool failing; // measurements fail
    bool giving_up; // the next wake is not waited for
    bool abandoned;
    bool missed;
    bool waking;
    bool polled_lately;
    bool pm_down;
    float volume_db; // the player's
    uint32_t now;
    unsigned seed;
} world;

static aka_hp_logic_t hp;
static char history[1024];

static void note(const char *what)
{
    strncat(history, what, sizeof(history) - strlen(history) - 2);
    strcat(history, " ");
}

// ---------------- what may be heard ----------------

static bool audible(void)
{
    return fake_rail_on() && !fake_reset_asserted() && !(fake_register(CS_REG_PDN) & CS_PDN_HP)
           && (fake_register(CS_REG_PCM_CTL1) & 0x03) == 0;
}

static bool above_cap(void)
{
    return (fake_register(CS_REG_HP_OUTPUT) & 0x30) != 0
           || fake_register(CS_REG_PCM_VOL_A) < CAP_STEPS
           || fake_register(CS_REG_PCM_VOL_B) < CAP_STEPS
           || fake_register(CS_REG_DSD_VOL_A) < CAP_STEPS
           || fake_register(CS_REG_DSD_VOL_B) < CAP_STEPS;
}

static void check(void)
{
    if (!world.proven && audible()) {
        TEST_ASSERT_FALSE_MESSAGE(above_cap(), history);
    }
}

// Every write on the bus is looked at, so no passing state is missed.
esp_err_t __wrap_aka_cs43131_port_write(const uint8_t *data, size_t size)
{
    const esp_err_t err = __real_aka_cs43131_port_write(data, size);
    check();
    return err;
}

esp_err_t __wrap_cs43131_read(uint32_t reg, uint8_t *value)
{
    const esp_err_t err = __real_cs43131_read(reg, value);
    if (err == ESP_OK && reg == CS_REG_INT_STATUS_1) {
        *value = (uint8_t)(world.flag ? *value | UNPLUG_FLAG : *value & ~UNPLUG_FLAG);
        world.flag = false;
    }
    return err;
}

static void set_chip(void)
{
    fake_setup_t setup = fake_default_setup();
    setup.hp_status = world.jack != 0 ? PRESENT_STATUS : ABSENT_STATUS;
    setup.ohm_a = setup.ohm_b = world.ohm;
    setup.load_error = world.failing ? 0x08 : 0;
    fake_change_setup(setup);
}

// ---------------- the board, as the plug logic sees it ----------------

aka_hp_read_t aka_hp_port_read(void)
{
    bool present = false;
    uint8_t status = 0;
    if (cs43131_hp_status(&present, &status) != ESP_OK) {
        return AKA_HP_READ_OFF;
    }
    return present ? AKA_HP_READ_PRESENT : AKA_HP_READ_ABSENT;
}
bool aka_hp_port_waking(void)
{
    return world.waking;
}
bool aka_hp_port_wake_missed(void)
{
    const bool missed = world.missed;
    world.missed = false;
    return missed;
}
void aka_hp_port_wait_ms(uint32_t ms)
{
    world.now += ms;
}
esp_err_t aka_hp_port_measure_load(float *ohm)
{
    if (world.abandoned) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = aka_cs43131_measure_load(ohm);
    // Looked at, whatever came out: a failed reading ends at low gain.
    world.measured = world.jack;
    world.proven = world.proven || !world.giving_up;
    return err;
}
bool aka_hp_port_gain_now(aka_cs43131_gain_t *out)
{
    *out = cs43131_state.gain;
    return cs43131_state.on;
}
esp_err_t aka_hp_port_set_gain(aka_cs43131_gain_t gain)
{
    return aka_cs43131_set_gain(gain);
}
void aka_hp_port_lift(void)
{
    aka_hp_gate_lift();
}
unsigned aka_hp_port_power_ups(void)
{
    return aka_hp_standby_power_ups();
}
int aka_hp_port_start_volume(void)
{
    return VOL_SAFE;
}
// The player's scale stands for half dB steps here.
int aka_hp_port_volume(void)
{
    return VOL_SAFE + (int)((world.volume_db - VOL_SAFE_DB) * 2.0f);
}
esp_err_t aka_hp_port_set_volume(int volume)
{
    const float db = VOL_SAFE_DB + (float)(volume - VOL_SAFE) / 2.0f;
    const esp_err_t err = aka_cs43131_set_volume_db(db);
    if (err == ESP_OK) {
        world.volume_db = db;
    }
    return err;
}
bool aka_hp_port_auto(void)
{
    return true;
}
aka_cs43131_gain_t aka_hp_port_manual_gain(void)
{
    return AKA_CS43131_GAIN_HIGH;
}
bool aka_hp_port_pause(void)
{
    if (world.waking || !audible()) {
        return false;
    }
    (void)aka_cs43131_mute(true);
    return true;
}
void aka_hp_port_resume(void)
{
    (void)aka_cs43131_mute(false);
}
bool aka_hp_port_playing(void)
{
    return audible();
}
bool aka_hp_port_profile_find(float ohm, aka_cs43131_gain_t *gain)
{
    (void)ohm;
    (void)gain;
    return true;
}
bool aka_hp_port_profile_louder(void)
{
    return false;
}
void aka_hp_port_profile_apply(void) {}
void aka_hp_port_toast(const char *text)
{
    (void)text;
}

// ---------------- the headphones task and aka_pm ----------------

bool aka_hp_task_wake_busy(void)
{
    return false;
}
bool aka_hp_task_wake_begin(void)
{
    return true;
}
void aka_hp_task_wake_end(void) {}
bool aka_hp_task_wake_abandoned(void)
{
    return world.abandoned;
}
bool aka_hp_task_polled_lately(void)
{
    return world.polled_lately;
}

// As publish_plug() in aka_hp_task.c.
static void publish(void)
{
    aka_hp_standby_plugged(hp.state == AKA_HP_IN && !hp.recheck && !hp.unchecked && !hp.unproven);
}

static void poll(void)
{
    world.now += AKA_HP_POLL_MS;
    if (!world.polled_lately) {
        aka_hp_logic_stalled(&hp);
    }
    aka_hp_logic_poll(&hp, world.now);
    publish();
    world.polled_lately = true;
}

// As serve_wake(). A caller that gives up lets the task go on: the worst case.
void aka_hp_task_wake(bool same_plug)
{
    if (aka_hp_port_wake_missed()) {
        aka_hp_logic_wake_missed(&hp, world.now);
    }
    if (world.giving_up) {
        world.abandoned = true;
        world.missed = true;
        world.proven = false; // even the same plug: the sound did not wait
        note("(gave-up)");
    }
    world.waking = true;
    aka_hp_logic_wake(&hp, same_plug, world.now);
    world.waking = false;
    publish();
    world.polled_lately = true;
}

static float saved_db;
static aka_cs43131_gain_t saved_gain;

esp_err_t __real_aka_pm_dac_down(void)
{
    saved_db = -(float)cs43131_state.volume_steps / 2.0f;
    saved_gain = cs43131_state.gain;
    world.pm_down = true;
    return __wrap_aka_cs43131_power_down();
}

// As aka_pm: the driver's init, then the old volume and gain.
esp_err_t __real_aka_pm_dac_up(void)
{
    if (!world.pm_down || cs43131_state.on) {
        world.pm_down = false;
        return ESP_OK;
    }
    // Power comes back: only a plug that was measured and never left is known.
    world.proven = world.jack != 0 && world.jack == world.measured;
    esp_err_t err = aka_cs43131_init();
    set_chip();
    if (err == ESP_OK) {
        err = aka_cs43131_set_volume_db(saved_db);
    }
    if (err == ESP_OK) {
        err = aka_cs43131_set_gain(saved_gain);
    }
    world.pm_down = false;
    return err;
}

bool aka_pm_dac_is_down(void)
{
    return world.pm_down && !cs43131_state.on;
}
void aka_shutdown_register(aka_shutdown_t *node)
{
    (void)node;
}
void aka_module_register(void *module)
{
    (void)module;
}

// ---------------- the events ----------------

static void wake(void)
{
    if (aka_pm_dac_is_down()) {
        (void)__wrap_aka_pm_dac_up();
        world.abandoned = false;
        world.giving_up = false;
    }
}

static void play(void)
{
    wake();
    (void)aka_cs43131_mute(false);
}

static void stop(void)
{
    (void)aka_cs43131_mute(true);
}

static void power_down(void)
{
    if (cs43131_state.on) {
        stop();
        if (cs43131_state.output_on) {
            aka_cs43131_port_lock();
            (void)cs43131_output_stop();
            aka_cs43131_port_unlock();
        }
        (void)__wrap_aka_pm_dac_down();
    }
}

static void unplug(void)
{
    if (world.jack != 0) {
        world.jack = 0;
        world.flag = fake_rail_on() && !fake_reset_asserted();
        set_chip();
        // The DAC's 250 ms debounce both ways is longer than a poll's interval:
        // a task that is not stalled sees the jack empty before anything else
        // can happen. A stalled one does not.
        if (cs43131_state.on && world.polled_lately) {
            poll();
        }
    }
}

static void swap(float ohm)
{
    unplug();
    world.jack = ++world.inserted;
    world.ohm = ohm;
    set_chip();
}

static void swap_low(void)
{
    swap(16.0f);
}
static void swap_high(void)
{
    swap(250.0f);
}
static void settle(void)
{
    for (int i = 0; i < 6; i++) {
        poll();
    }
}
static void stall(void)
{
    world.polled_lately = false;
}
static void give_up_next(void)
{
    world.giving_up = aka_pm_dac_is_down();
}
static void fail_measures(void)
{
    world.failing = !world.failing;
    set_chip();
}
// The console and the buttons: whoever asks, whenever.
static void loud_volume(void)
{
    wake();
    if (aka_cs43131_set_volume_db(0.0f) == ESP_OK) {
        world.volume_db = 0.0f;
    }
}
static void high_gain(void)
{
    wake();
    (void)aka_cs43131_set_gain(AKA_CS43131_GAIN_HIGH);
}
static void hp_measure(void)
{
    if (aka_hp_logic_measure(&hp, world.now)) {
        publish();
        world.polled_lately = true;
    }
}
static void settings_changed(void)
{
    aka_hp_logic_settings_changed(&hp);
}
static void dsd(void)
{
    (void)aka_cs43131_set_dop(true);
    (void)aka_cs43131_set_format(176400, 24);
}
static void dac_off_on(void)
{
    if (cs43131_state.on) {
        (void)__wrap_aka_cs43131_power_down();
        world.proven = world.jack != 0 && world.jack == world.measured;
        (void)aka_cs43131_init();
        set_chip();
    }
}

// An audio restart after a fault: down and up at once, the levels put back,
// and whatever played goes on. No poll sees the DAC off.
static void restart(void)
{
    if (!cs43131_state.on) {
        return;
    }
    const bool playing = audible();
    const float db = -(float)cs43131_state.volume_steps / 2.0f;
    const aka_cs43131_gain_t gain = cs43131_state.gain;
    (void)__wrap_aka_cs43131_power_down();
    world.proven = world.jack != 0 && world.jack == world.measured;
    (void)aka_cs43131_init();
    set_chip();
    (void)aka_cs43131_set_volume_db(db);
    (void)aka_cs43131_set_gain(gain);
    if (playing) {
        (void)aka_cs43131_mute(false);
    }
}

// Whether the chip has what was asked for: nothing is held down.
static bool at_its_level(void)
{
    return fake_register(CS_REG_PCM_VOL_A) == cs43131_state.volume_steps
           && fake_register(CS_REG_HP_OUTPUT) >> 4 == (int)cs43131_state.gain;
}

static const struct {
    const char *name;
    void (*run)(void);
} EVENT[] = {
    {"poll", poll},
    {"settle", settle},
    {"play", play},
    {"stop", stop},
    {"down", power_down},
    {"down", power_down},
    {"wake", wake},
    {"unplug", unplug},
    {"swap16", swap_low},
    {"swap250", swap_high},
    {"stall", stall},
    {"give-up", give_up_next},
    {"fail", fail_measures},
    {"vol0", loud_volume},
    {"high", high_gain},
    {"measure", hp_measure},
    {"setting", settings_changed},
    {"dsd", dsd},
    {"off-on", dac_off_on},
    {"restart", restart},
};

static unsigned draw(unsigned below)
{
    world.seed = world.seed * 1103515245u + 12345u;
    return (world.seed >> 16) % below;
}

// Booted with headphones in, or not.
static void boot(unsigned seed)
{
    (void)aka_hp_standby_off();
    (void)aka_cs43131_power_down();
    memset(&world, 0, sizeof(world));
    history[0] = '\0';
    world.seed = seed;
    world.ohm = 250.0f;
    world.polled_lately = true;
    world.volume_db = -30.0f;
    fake_reset(fake_default_setup());
    set_chip();
    TEST_ASSERT_EQUAL(ESP_OK, aka_cs43131_init());
    set_chip();
    hp = aka_hp_logic_start();
    if (draw(4) != 0) {
        swap(250.0f);
        settle();
    }
}

void setUp(void) {}
void tearDown(void) {}

// The usual day, so that the random ones are known to reach loud levels at all.
static void test_a_measured_plug_gets_its_level_back_and_a_swapped_one_does_not(void)
{
    boot(1);
    swap(250.0f);
    settle();
    loud_volume();
    play();
    TEST_ASSERT_TRUE(audible() && above_cap());
    stop();
    power_down();
    play();
    TEST_ASSERT_TRUE_MESSAGE(above_cap(), "the same headphones lost their level");
    stop();
    power_down();
    swap(250.0f);
    give_up_next();
    play();
    TEST_ASSERT_TRUE(audible());
    TEST_ASSERT_FALSE_MESSAGE(above_cap(), "loud without a look");
    settings_changed();
    high_gain();
    loud_volume();
    TEST_ASSERT_FALSE_MESSAGE(above_cap(), "a late command got through");
}

static void test_a_restart_under_sound_gets_its_level_back(void)
{
    boot(1);
    unplug();
    swap(250.0f);
    settle();
    loud_volume();
    play();
    TEST_ASSERT_TRUE(audible() && above_cap());
    restart();
    TEST_ASSERT_TRUE(audible());
    TEST_ASSERT_FALSE(above_cap()); // the power-up closed the gate
    settle();
    settle();
    TEST_ASSERT_TRUE_MESSAGE(at_its_level(), "stuck low after a restart");
    TEST_ASSERT_TRUE(above_cap());
}

static void test_events_in_any_order_never_pass_the_cap_without_proof(void)
{
    static const unsigned COUNT = sizeof(EVENT) / sizeof(EVENT[0]);
    unsigned loud = 0;
    unsigned quiet_unproven = 0;
    for (unsigned sequence = 0; sequence < SEQUENCES; sequence++) {
        boot(sequence * 7919u + 1u);
        for (int i = 0; i < EVENTS; i++) {
            const unsigned which = draw(COUNT);
            note(EVENT[which].name);
            EVENT[which].run();
            check();
            loud += audible() && above_cap();
            quiet_unproven += audible() && !world.proven;
        }
        world.abandoned = false;
        // And never stuck: a plug that is in and was not given up on has its
        // level back once the task has had a few polls.
        note("end:");
        world.polled_lately = true;
        settle();
        settle();
        if (cs43131_state.on && world.jack != 0 && !hp.unchecked) {
            TEST_ASSERT_TRUE_MESSAGE(at_its_level(), history);
        }
        check();
    }
    // Both sides of the rule were really visited.
    TEST_ASSERT_GREATER_THAN_UINT(1000, loud);
    TEST_ASSERT_GREATER_THAN_UINT(1000, quiet_unproven);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_measured_plug_gets_its_level_back_and_a_swapped_one_does_not);
    RUN_TEST(test_a_restart_under_sound_gets_its_level_back);
    RUN_TEST(test_events_in_any_order_never_pass_the_cap_without_proof);
    return UNITY_END();
}
