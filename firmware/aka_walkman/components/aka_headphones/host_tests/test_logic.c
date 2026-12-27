// E-1 (gain), E-7, E-8, E-9: the plug logic against a fake DAC and player.
#include <stdio.h>
#include <string.h>

#include "aka_hp_logic.h"
#include "aka_hp_measure.h"
#include "aka_hp_port.h"
#include "host_log.h"
#include "unity.h"

#define VOL_SAFE 30 // -30 dB
#define VOL_MINUS_10_DB 77

static struct {
    aka_hp_read_t read;
    float ohm[8]; // readings in the order of the calls
    esp_err_t err[8];
    int calls;
    bool dac_on;
    aka_cs43131_gain_t gain;
    int volume;
    int volume_writes;
    unsigned power_ups;
    bool auto_gain;
    aka_cs43131_gain_t manual;
    bool playing;
    bool paused_by_us;
    bool pull_during_measure;
    char trace[512]; // pause, measure, resume, gain and volume in order
    char toast[64];
    int profiles_applied;
    bool profiles_unreadable;
    bool profile_louder; // applying it would take attenuation away
    int volume_at_apply;
    bool trace_profile;
    bool same_headphones; // their gain may come back under their own volume
    uint32_t now;
    uint32_t first_call_at;
    bool waking;
    bool missed;
    uint32_t insert_until; // the detect drops out before this
    uint32_t dropped_at;   // the last time it did
    uint32_t detect_at; // the DAC says neither before this
} fake;

static aka_hp_logic_t hp;

static void trace(const char *what)
{
    strncat(fake.trace, what, sizeof(fake.trace) - strlen(fake.trace) - 2);
    strcat(fake.trace, " ");
}

aka_hp_read_t aka_hp_port_read(void)
{
    if (!fake.dac_on) {
        return AKA_HP_READ_OFF;
    }
    if (fake.now < fake.detect_at) {
        return AKA_HP_READ_UNKNOWN;
    }
    if (fake.now < fake.insert_until && fake.now / 100 % 4 == 0) {
        fake.dropped_at = fake.now;
        return AKA_HP_READ_UNKNOWN; // still going in
    }
    return fake.read;
}

bool aka_hp_port_waking(void) { return fake.waking; }
unsigned aka_hp_port_power_ups(void) { return fake.power_ups; }

void aka_hp_port_lift(void)
{
    TEST_ASSERT_TRUE_MESSAGE(fake.volume <= VOL_SAFE || fake.same_headphones,
                             "cap lifted with the volume up");
}

bool aka_hp_port_wake_missed(void)
{
    const bool missed = fake.missed;
    fake.missed = false;
    return missed;
}
void aka_hp_port_wait_ms(uint32_t ms) { fake.now += ms; }

esp_err_t aka_hp_port_measure_load(float *ohm)
{
    TEST_ASSERT_FALSE_MESSAGE(fake.playing, "measured while playing");
    const int call = fake.calls++;
    if (call == 0) {
        fake.first_call_at = fake.now;
    }
    trace("measure");
    if (fake.pull_during_measure) {
        fake.read = AKA_HP_READ_ABSENT;
        return ESP_ERR_NOT_FOUND;
    }
    *ohm = fake.ohm[call % 8];
    return fake.err[call % 8];
}

bool aka_hp_port_gain_now(aka_cs43131_gain_t *out)
{
    *out = fake.gain;
    return fake.dac_on;
}

esp_err_t aka_hp_port_set_gain(aka_cs43131_gain_t gain)
{
    if (gain > fake.gain) {
        TEST_ASSERT_FALSE_MESSAGE(fake.playing, "gain raised on playing audio");
        TEST_ASSERT_TRUE_MESSAGE(fake.volume <= VOL_SAFE || fake.same_headphones,
                                 "gain raised with the volume up");
    }
    if (gain != fake.gain) {
        trace(gain == AKA_CS43131_GAIN_HIGH  ? "high"
              : gain == AKA_CS43131_GAIN_MID ? "mid"
                                             : "low");
    }
    fake.gain = gain;
    return fake.dac_on ? ESP_OK : ESP_ERR_INVALID_STATE;
}

int aka_hp_port_start_volume(void) { return VOL_SAFE; }
int aka_hp_port_volume(void) { return fake.volume; }

esp_err_t aka_hp_port_set_volume(int volume)
{
    if (volume != fake.volume) {
        trace("vol"); // a change that is heard
    }
    fake.volume_writes++;
    fake.volume = volume;
    return ESP_OK;
}

bool aka_hp_port_auto(void) { return fake.auto_gain; }
aka_cs43131_gain_t aka_hp_port_manual_gain(void) { return fake.manual; }

bool aka_hp_port_pause(void)
{
    if (!fake.playing) {
        return false;
    }
    trace("pause");
    fake.playing = false;
    fake.paused_by_us = true;
    return true;
}

void aka_hp_port_resume(void)
{
    if (fake.paused_by_us) {
        trace("resume");
        fake.playing = true;
        fake.paused_by_us = false;
    }
}

bool aka_hp_port_playing(void) { return fake.playing; }

bool aka_hp_port_profile_find(float ohm, aka_cs43131_gain_t *gain)
{
    (void)ohm;
    (void)gain;
    return !fake.profiles_unreadable;
}

void aka_hp_port_profile_apply(void)
{
    TEST_ASSERT_FALSE_MESSAGE(fake.playing, "profile changed on playing audio");
    fake.profiles_applied++;
    fake.volume_at_apply = fake.volume;
    if (fake.trace_profile) {
        trace("profile");
    }
}

bool aka_hp_port_profile_louder(void) { return fake.profile_louder; }

void aka_hp_port_toast(const char *text)
{
    snprintf(fake.toast, sizeof(fake.toast), "%s", text);
}

static void readings(float first, float second)
{
    fake.calls = 0;
    for (int i = 0; i < 8; i++) {
        fake.ohm[i] = i % 2 == 0 ? first : second;
        fake.err[i] = ESP_OK;
    }
}

// Polls every 250 ms for `ms`.
static void run(uint32_t ms)
{
    for (uint32_t at = 0; at < ms; at += AKA_HP_POLL_MS) {
        fake.now += AKA_HP_POLL_MS;
        aka_hp_logic_poll(&hp, fake.now);
    }
}

static void plug(void)
{
    fake.read = AKA_HP_READ_PRESENT;
}

static void unplug(void)
{
    fake.read = AKA_HP_READ_ABSENT;
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.dac_on = true;
    fake.read = AKA_HP_READ_ABSENT;
    fake.auto_gain = true;
    fake.manual = AKA_CS43131_GAIN_HIGH;
    fake.volume = VOL_SAFE;
    hp = aka_hp_logic_start();
    run(500);
    readings(250, 250);
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_gain_for_load(void)
{
    static const struct {
        float ohm;
        aka_cs43131_gain_t gain;
    } CASES[] = {{16, AKA_CS43131_GAIN_LOW},   {31, AKA_CS43131_GAIN_LOW},
                 {32, AKA_CS43131_GAIN_MID},   {150, AKA_CS43131_GAIN_MID},
                 {151, AKA_CS43131_GAIN_HIGH}, {600, AKA_CS43131_GAIN_HIGH}};
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        setUp();
        fake.volume = VOL_MINUS_10_DB;
        fake.gain = AKA_CS43131_GAIN_LOW;
        fake.playing = true;
        readings(CASES[i].ohm, CASES[i].ohm);
        plug();
        run(2000);
        TEST_ASSERT_EQUAL(CASES[i].gain, fake.gain);
        TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
        // Volume and gain are in place before the sound comes back.
        TEST_ASSERT_NOT_NULL(strstr(fake.trace, "resume"));
        TEST_ASSERT_EQUAL_STRING("resume ", strstr(fake.trace, "resume"));
        TEST_ASSERT_TRUE(fake.playing);
    }
    TEST_ASSERT_EQUAL_STRING("600 ohm HIGH", fake.toast);
}

static void test_manual_gain_wins(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_MID;
    fake.volume = VOL_MINUS_10_DB;
    plug();
    run(2000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_MID, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    TEST_ASSERT_EQUAL(0, fake.profiles_applied);
}

static void test_plug_while_idle_measures_once(void)
{
    plug();
    run(5000);
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_EQUAL(AKA_HP_IN, hp.state);
    TEST_ASSERT_NULL(strstr(fake.trace, "pause"));
    TEST_ASSERT_NULL(strstr(fake.trace, "resume"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "hp: plugged ohm=250.0 gain=high"));
    TEST_ASSERT_EQUAL(1, fake.profiles_applied);
}

static void test_plug_while_playing_pauses_measures_resumes(void)
{
    fake.playing = true;
    plug();
    run(250);
    TEST_ASSERT_FALSE(fake.playing); // at the first poll
    TEST_ASSERT_EQUAL(0, fake.calls);
    run(2000);
    TEST_ASSERT_EQUAL_STRING("pause measure measure high resume ", fake.trace);
}

static void test_unplug_while_playing_pauses_and_goes_low(void)
{
    plug();
    run(2000);
    fake.playing = true;
    fake.paused_by_us = false;
    unplug();
    run(250);
    TEST_ASSERT_FALSE(fake.playing);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "hp: unplugged"));
    // And stays paused at the next plug-in.
    plug();
    run(3000);
    TEST_ASSERT_FALSE(fake.playing);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
}

static void test_unplug_during_the_wait(void)
{
    fake.playing = true;
    plug();
    run(500);
    unplug();
    run(3000);
    TEST_ASSERT_EQUAL(0, fake.calls);
    TEST_ASSERT_EQUAL(AKA_HP_OUT, hp.state);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_FALSE(fake.playing);
}

static void test_unplug_during_measurement_is_dropped(void)
{
    fake.playing = true;
    fake.pull_during_measure = true;
    plug();
    run(3000);
    TEST_ASSERT_EQUAL(AKA_HP_OUT, hp.state);
    TEST_ASSERT_FALSE(hp.measured);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_NULL(strstr(fake.trace, "high"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "hp: plugged"));
}

static void test_bouncing_plug(void)
{
    fake.playing = true;
    plug();
    run(500);
    unplug();
    run(500);
    plug();
    const uint32_t last_change = fake.now + AKA_HP_POLL_MS;
    run(4000);
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_TRUE(fake.first_call_at - last_change >= AKA_HP_STABLE_MS);
    TEST_ASSERT_TRUE(fake.playing); // a bounce is not a removal
}

static void test_debounce_reading_restarts_the_wait(void)
{
    plug();
    run(750);
    fake.read = AKA_HP_READ_UNKNOWN;
    run(250);
    plug();
    const uint32_t back = fake.now + AKA_HP_POLL_MS;
    run(3000);
    TEST_ASSERT_TRUE(fake.first_call_at - back >= AKA_HP_STABLE_MS);
}

static void test_play_during_the_wait_is_held(void)
{
    plug();
    run(500);
    fake.playing = true; // the user presses play
    run(3000);
    TEST_ASSERT_EQUAL_STRING("pause measure measure high resume ", fake.trace);
}

// Previous gain high, volume up, then a measurement of new headphones.
static void replug_from_high(float first, float second, esp_err_t second_err)
{
    plug();
    run(2000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    fake.volume = VOL_MINUS_10_DB;
    readings(first, second);
    fake.err[1] = second_err;
    aka_host_log_reset();
    fake.same_headphones = true;
    TEST_ASSERT_TRUE(aka_hp_logic_measure(&hp, fake.now));
}

static void test_two_readings_agree(void)
{
    replug_from_high(22.5f, 22.2f, ESP_OK);
    TEST_ASSERT_EQUAL_FLOAT(22.2f, hp.ohm);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);

    setUp();
    replug_from_high(250, 280, ESP_OK);
    TEST_ASSERT_EQUAL_FLOAT(250, hp.ohm);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume); // the same headphones

    setUp();
    replug_from_high(9, 11, ESP_OK);
    TEST_ASSERT_EQUAL_FLOAT(9, hp.ohm);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "measure failed"));
}

static void expect_failed(void)
{
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "hp: measure failed"));
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
}

static void test_two_readings_disagree(void)
{
    replug_from_high(250, 300, ESP_OK);
    expect_failed();
}

static void test_second_reading_fails(void)
{
    replug_from_high(250, 0, ESP_ERR_INVALID_RESPONSE);
    expect_failed();
}

static void test_failed_measure_on_plug_in(void)
{
    fake.gain = AKA_CS43131_GAIN_HIGH; // what was restored
    fake.volume = VOL_MINUS_10_DB;
    fake.err[0] = fake.err[1] = ESP_ERR_INVALID_RESPONSE;
    fake.playing = true;
    plug();
    run(3000);
    expect_failed();
    TEST_ASSERT_EQUAL(2, fake.calls); // no retry
}

static void test_readings_out_of_range(void)
{
    readings(5000, 5000);
    plug();
    run(3000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_FALSE(hp.measured);
}

static void test_unreadable_profiles_mean_low(void)
{
    fake.profiles_unreadable = true;
    plug();
    run(3000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    TEST_ASSERT_EQUAL(0, fake.profiles_applied);
}

static void test_no_headphones_toast_once_a_playback(void)
{
    fake.playing = true;
    run(250);
    TEST_ASSERT_EQUAL_STRING("No headphones", fake.toast);
    TEST_ASSERT_TRUE(fake.playing);
    fake.toast[0] = '\0';
    run(1000);
    TEST_ASSERT_EQUAL_STRING("", fake.toast);
    fake.playing = false;
    run(250);
    fake.playing = true;
    run(250);
    TEST_ASSERT_EQUAL_STRING("No headphones", fake.toast);
}

static void test_a_gain_set_too_high_is_taken_back(void)
{
    fake.gain = AKA_CS43131_GAIN_HIGH; // nothing plugged in
    run(250);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
}

static void test_dac_power_cycle_measures_again(void)
{
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.dac_on = false;
    run(1000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain); // for the next stream
    readings(16, 16); // other headphones now
    fake.dac_on = true;
    run(3000);
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
}

static void test_dac_power_cycle_keeps_the_same_headphones(void)
{
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.dac_on = false;
    run(1000);
    fake.dac_on = true;
    fake.playing = true;
    fake.same_headphones = true;
    run(3000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume);
    TEST_ASSERT_TRUE(fake.playing);
}

// Auto switched on while the same headphones are checked again: the volume was
// set for the gain picked by hand, so a higher one brings it down.
static void test_auto_on_during_a_recheck_lowers_the_volume(void)
{
    for (int by_command = 0; by_command < 2; by_command++) {
        setUp();
        fake.auto_gain = false;
        fake.manual = AKA_CS43131_GAIN_LOW;
        plug();
        run(2000);
        fake.volume = VOL_MINUS_10_DB;
        fake.same_headphones = true;
        if (by_command) { // switched on while `hp measure` runs
            fake.auto_gain = true;
            TEST_ASSERT_TRUE(aka_hp_logic_measure(&hp, fake.now));
        } else { // switched on while the DAC is back and the plug settles
            fake.dac_on = false;
            run(1000);
            fake.dac_on = true;
            run(250);
            fake.auto_gain = true;
            aka_hp_logic_settings_changed(&hp);
            run(3000);
        }
        TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
        TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    }
}

static void test_auto_switched_on_lowers_the_volume_to_raise(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_LOW;
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.auto_gain = true;
    aka_hp_logic_settings_changed(&hp);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
}

static void test_auto_switched_on_while_playing_raises_last(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_LOW;
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.playing = true;
    fake.trace[0] = '\0';
    fake.trace_profile = true;
    fake.auto_gain = true;
    aka_hp_logic_settings_changed(&hp);
    // In silence: the profile's preamp is in before the gain goes up.
    TEST_ASSERT_EQUAL_STRING("pause profile vol high resume ", fake.trace);
}

// Switching Auto on may take out a profile, and its preamp with it.
static void test_auto_switched_on_lowers_the_volume_before_a_louder_profile(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_HIGH; // no raise of the gain to lower it for
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.playing = true;
    fake.auto_gain = true;
    fake.profile_louder = true;
    fake.trace_profile = true;
    fake.trace[0] = '\0';
    aka_hp_logic_settings_changed(&hp);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume_at_apply);
    TEST_ASSERT_EQUAL_STRING("pause vol profile resume ", fake.trace);
}

static void test_auto_switched_on_keeps_the_volume_for_a_quieter_profile(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_HIGH;
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.auto_gain = true;
    aka_hp_logic_settings_changed(&hp);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume);
}

// What the `gain` setting shows while Auto picks: a step from there must not be
// a jump from a gain that was never in force.
static void test_shown_gain_is_the_gain_in_force(void)
{
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW,
                      aka_hp_logic_shown_gain(&hp, AKA_CS43131_GAIN_HIGH)); // nothing in
    plug();
    run(2000); // 250 ohm
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH,
                      aka_hp_logic_shown_gain(&hp, AKA_CS43131_GAIN_HIGH));
    // The DAC stayed lower than what was picked: that is what is heard.
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW,
                      aka_hp_logic_shown_gain(&hp, AKA_CS43131_GAIN_LOW));
    unplug();
    run(500);
    // A gain the user has just set is not taken for Auto's.
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW,
                      aka_hp_logic_shown_gain(&hp, AKA_CS43131_GAIN_MID));
}

// ---------------- the DAC back from an idle power-down ----------------

// 250 ohm headphones, the volume turned up, then the DAC powered down.
static void asleep(void)
{
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.dac_on = false;
    run(1000);
    fake.gain = AKA_CS43131_GAIN_HIGH; // aka_pm puts back what it saved
    fake.calls = 0;
    fake.trace[0] = '\0';
    fake.toast[0] = '\0';
}

// As the board does it: the DAC comes up, the decision is made while the
// caller waits, then the polls go on.
static void wake(bool same_plug)
{
    fake.waking = true;
    fake.dac_on = true;
    fake.same_headphones = same_plug; // their own volume may stay
    fake.detect_at = fake.now + 250;
    aka_hp_logic_poll(&hp, fake.now); // a poll in between must do nothing
    aka_hp_logic_wake(&hp, same_plug, fake.now);
    fake.waking = false;
}

static void nothing_is_interrupted_afterwards(void)
{
    fake.playing = true;
    const int calls = fake.calls;
    fake.trace[0] = '\0';
    run(3000);
    TEST_ASSERT_EQUAL(calls, fake.calls);
    TEST_ASSERT_EQUAL_STRING("", fake.trace);
    TEST_ASSERT_TRUE(fake.playing);
}

static void test_wake_with_the_same_headphones(void)
{
    asleep();
    const uint32_t from = fake.now;
    wake(true);
    TEST_ASSERT_EQUAL(from, fake.now); // no waiting at all
    TEST_ASSERT_EQUAL(0, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume);
    TEST_ASSERT_EQUAL_STRING("", fake.trace);
    TEST_ASSERT_EQUAL_STRING("", fake.toast);
    nothing_is_interrupted_afterwards();
}

static void test_wake_with_a_swapped_pair(void)
{
    asleep();
    readings(16, 16); // earphones where the 250 ohm ones were
    wake(false);
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    // The old gain is gone before the first reading, and the volume with them.
    TEST_ASSERT_EQUAL_STRING("low measure measure vol ", fake.trace);
    nothing_is_interrupted_afterwards();
}

static void test_wake_with_a_swap_to_a_higher_gain(void)
{
    readings(16, 16);
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.dac_on = false;
    run(1000);
    readings(250, 250);
    fake.trace[0] = '\0';
    wake(false); // the fake refuses a raise with the volume up
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL_STRING("measure measure vol high ", fake.trace);
}

// The same impedance proves nothing: after an unplug the volume is the safe one.
static void test_wake_after_a_swap_to_the_same_impedance(void)
{
    asleep();
    wake(false);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
}

static void test_wake_after_an_unplug(void)
{
    asleep();
    fake.read = AKA_HP_READ_ABSENT;
    wake(false);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(0, fake.calls);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume); // nothing to protect
    TEST_ASSERT_EQUAL_STRING("low ", fake.trace);     // and nothing paused
    fake.playing = true;
    run(1000);
    TEST_ASSERT_TRUE(fake.playing);
    TEST_ASSERT_EQUAL_STRING("No headphones", fake.toast);
}

static void test_wake_after_a_new_plug_in(void)
{
    fake.volume = VOL_MINUS_10_DB;
    fake.dac_on = false;
    run(1000);
    plug(); // put in while the DAC was off
    wake(false);
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    nothing_is_interrupted_afterwards();
}

static void test_wake_with_a_failed_measurement(void)
{
    asleep();
    fake.err[1] = ESP_ERR_INVALID_RESPONSE;
    wake(false);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    TEST_ASSERT_EQUAL_STRING("Measure failed LOW", fake.toast);
    nothing_is_interrupted_afterwards();
}

static void test_wake_when_the_detect_never_says(void)
{
    asleep();
    fake.read = AKA_HP_READ_UNKNOWN;
    const uint32_t from = fake.now;
    wake(false);
    TEST_ASSERT_TRUE(fake.now - from >= AKA_HP_PLUG_MS);
    TEST_ASSERT_EQUAL(0, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
}

// Plugged in and play pressed at once: not measured while it is going in.
static void test_wake_lets_a_plug_settle_first(void)
{
    asleep();
    fake.insert_until = fake.now + 1200;
    const uint32_t from = fake.now;
    fake.calls = 0;
    wake(false);
    TEST_ASSERT_TRUE(fake.dropped_at > from + 800); // it did bounce for a while
    TEST_ASSERT_TRUE(fake.first_call_at - fake.dropped_at >= AKA_HP_STABLE_MS);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    nothing_is_interrupted_afterwards();
}

// Plugged in while the DAC was off, and the caller did not wait for the look.
static void test_a_missed_wake_after_a_new_plug_in_is_not_paused(void)
{
    fake.dac_on = false;
    run(1000);
    plug();
    fake.dac_on = true;
    aka_hp_logic_wake_missed(&hp, fake.now);
    nothing_is_interrupted_afterwards();
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
}

// The task was busy past the wait: its next poll must see that first.
static void test_the_poll_after_a_missed_wake_pauses_nothing(void)
{
    asleep();
    fake.dac_on = true;
    fake.playing = true;
    fake.missed = true;
    run(3000);
    TEST_ASSERT_TRUE(fake.playing);
    TEST_ASSERT_EQUAL_STRING("low ", fake.trace);
    TEST_ASSERT_EQUAL(0, fake.calls);
    TEST_ASSERT_TRUE(hp.unchecked);
}

// As the task does it: the miss is noted first, then what was queued meanwhile.
static void test_what_was_queued_acts_after_the_missed_wake(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_LOW;
    asleep();
    fake.dac_on = true;
    fake.missed = true;
    fake.playing = true;
    fake.auto_gain = true; // switched on while the task was busy
    TEST_ASSERT_TRUE(aka_hp_logic_catch_up(&hp, fake.now));
    aka_hp_logic_settings_changed(&hp);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain); // not from the old reading
    TEST_ASSERT_TRUE(fake.playing);
    TEST_ASSERT_TRUE(aka_hp_logic_measure(&hp, fake.now)); // a queued `hp measure`
    run(250);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain); // and it stays
    TEST_ASSERT_TRUE(hp.measured);
    TEST_ASSERT_FALSE(aka_hp_logic_catch_up(&hp, fake.now));
}

// Still going in well after the wake began.
static void test_wake_waits_for_a_slow_plug(void)
{
    asleep();
    fake.insert_until = fake.now + 2400;
    fake.calls = 0;
    wake(false);
    TEST_ASSERT_TRUE(fake.first_call_at - fake.dropped_at >= AKA_HP_STABLE_MS);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
}

static void test_the_wake_after_a_missed_one_measures_again(void)
{
    asleep();
    fake.dac_on = true;
    aka_hp_logic_wake_missed(&hp, fake.now);
    TEST_ASSERT_TRUE(hp.unchecked);
    fake.dac_on = false;
    run(1000);
    wake(true); // even a proved plug: it was never looked at
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_SAFE, fake.volume);
    TEST_ASSERT_FALSE(hp.unchecked);
}

// The console may have turned the DAC itself up: the player's volume says
// nothing, so it is written all the same.
static void test_new_headphones_get_the_volume_written_even_when_low(void)
{
    asleep();
    fake.volume = VOL_SAFE - 10;
    fake.volume_writes = 0;
    wake(false);
    TEST_ASSERT_TRUE(fake.volume_writes > 0);
    TEST_ASSERT_EQUAL(VOL_SAFE - 10, fake.volume); // never turned up
    TEST_ASSERT_EQUAL_STRING("low measure measure high ", fake.trace);
}

// Swapped headphones look unchanged after a gap in the polling: until measured
// again, the standby is not to vouch for them.
static void test_a_stall_unproves_the_plug_until_it_is_measured(void)
{
    plug();
    run(2000);
    TEST_ASSERT_FALSE(hp.unproven);
    aka_hp_logic_stalled(&hp);
    TEST_ASSERT_TRUE(hp.unproven);
    run(1000);
    TEST_ASSERT_TRUE(hp.unproven); // seeing it in does not help
    TEST_ASSERT_TRUE(aka_hp_logic_measure(&hp, fake.now));
    TEST_ASSERT_FALSE(hp.unproven);
    fake.dac_on = false; // the standby does the watching
    aka_hp_logic_stalled(&hp);
    TEST_ASSERT_FALSE(hp.unproven);
}

// An audio restart after a fault: off and on again with no poll in between.
static void test_a_power_up_that_was_not_seen_is_measured(void)
{
    plug();
    run(2000);
    fake.volume = VOL_MINUS_10_DB;
    fake.same_headphones = true;
    fake.calls = 0;
    fake.power_ups++;
    run(2000);
    TEST_ASSERT_EQUAL(2, fake.calls);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, fake.gain);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume);
    run(2000);
    TEST_ASSERT_EQUAL(2, fake.calls); // once
}

static void test_wake_with_auto_off_keeps_the_gain_picked_by_hand(void)
{
    fake.auto_gain = false;
    fake.manual = AKA_CS43131_GAIN_MID;
    asleep();
    wake(true);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_MID, fake.gain);
    TEST_ASSERT_EQUAL(VOL_MINUS_10_DB, fake.volume);
}

// The caller gave up waiting: nothing may happen over its sound.
static void test_a_missed_wake_stays_low_and_quiet(void)
{
    asleep();
    fake.dac_on = true;
    aka_hp_logic_wake_missed(&hp, fake.now);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
    nothing_is_interrupted_afterwards();
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, fake.gain);
}

static void test_auto_off_never_leaves_an_unchosen_gain(void)
{
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, aka_hp_logic_auto_off_gain(&hp)); // empty
    plug();
    run(500);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, aka_hp_logic_auto_off_gain(&hp)); // settling
    run(2000);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_HIGH, aka_hp_logic_auto_off_gain(&hp));
    fake.err[0] = fake.err[1] = ESP_ERR_INVALID_RESPONSE;
    fake.calls = 0;
    TEST_ASSERT_TRUE(aka_hp_logic_measure(&hp, fake.now));
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, aka_hp_logic_auto_off_gain(&hp)); // failed
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_gain_for_load);
    RUN_TEST(test_manual_gain_wins);
    RUN_TEST(test_plug_while_idle_measures_once);
    RUN_TEST(test_plug_while_playing_pauses_measures_resumes);
    RUN_TEST(test_unplug_while_playing_pauses_and_goes_low);
    RUN_TEST(test_unplug_during_the_wait);
    RUN_TEST(test_unplug_during_measurement_is_dropped);
    RUN_TEST(test_bouncing_plug);
    RUN_TEST(test_debounce_reading_restarts_the_wait);
    RUN_TEST(test_play_during_the_wait_is_held);
    RUN_TEST(test_two_readings_agree);
    RUN_TEST(test_two_readings_disagree);
    RUN_TEST(test_second_reading_fails);
    RUN_TEST(test_failed_measure_on_plug_in);
    RUN_TEST(test_readings_out_of_range);
    RUN_TEST(test_unreadable_profiles_mean_low);
    RUN_TEST(test_no_headphones_toast_once_a_playback);
    RUN_TEST(test_a_gain_set_too_high_is_taken_back);
    RUN_TEST(test_dac_power_cycle_measures_again);
    RUN_TEST(test_dac_power_cycle_keeps_the_same_headphones);
    RUN_TEST(test_auto_on_during_a_recheck_lowers_the_volume);
    RUN_TEST(test_auto_switched_on_lowers_the_volume_to_raise);
    RUN_TEST(test_auto_switched_on_while_playing_raises_last);
    RUN_TEST(test_auto_switched_on_lowers_the_volume_before_a_louder_profile);
    RUN_TEST(test_auto_switched_on_keeps_the_volume_for_a_quieter_profile);
    RUN_TEST(test_shown_gain_is_the_gain_in_force);
    RUN_TEST(test_wake_with_the_same_headphones);
    RUN_TEST(test_wake_with_a_swapped_pair);
    RUN_TEST(test_wake_with_a_swap_to_a_higher_gain);
    RUN_TEST(test_wake_after_a_swap_to_the_same_impedance);
    RUN_TEST(test_wake_after_an_unplug);
    RUN_TEST(test_wake_after_a_new_plug_in);
    RUN_TEST(test_wake_with_a_failed_measurement);
    RUN_TEST(test_wake_when_the_detect_never_says);
    RUN_TEST(test_wake_with_auto_off_keeps_the_gain_picked_by_hand);
    RUN_TEST(test_a_missed_wake_stays_low_and_quiet);
    RUN_TEST(test_wake_lets_a_plug_settle_first);
    RUN_TEST(test_a_missed_wake_after_a_new_plug_in_is_not_paused);
    RUN_TEST(test_the_poll_after_a_missed_wake_pauses_nothing);
    RUN_TEST(test_what_was_queued_acts_after_the_missed_wake);
    RUN_TEST(test_wake_waits_for_a_slow_plug);
    RUN_TEST(test_the_wake_after_a_missed_one_measures_again);
    RUN_TEST(test_a_stall_unproves_the_plug_until_it_is_measured);
    RUN_TEST(test_a_power_up_that_was_not_seen_is_measured);
    RUN_TEST(test_new_headphones_get_the_volume_written_even_when_low);
    RUN_TEST(test_auto_off_never_leaves_an_unchosen_gain);
    return UNITY_END();
}
