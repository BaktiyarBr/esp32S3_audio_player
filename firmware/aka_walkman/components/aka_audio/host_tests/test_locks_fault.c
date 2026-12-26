// E-9: power locks, the clock fault, restart and the shutdown handler.
#include <stdint.h>
#include <string.h>

#include "aka_shutdown.h"
#include "fake_port.h"
#include "unity.h"

#define RATE 48000
#define FRAMES 48000 // 1 s

static int32_t frames[FRAMES * 2];

void setUp(void)
{
    fake_reset();
    for (size_t i = 0; i < FRAMES; i++) {
        frames[2 * i] = 1000000 + (int32_t)i * 16;
        frames[2 * i + 1] = frames[2 * i];
    }
}

void tearDown(void)
{
}

static void play(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, FRAMES, 0));
    fake_step(5);
}

static void locks_are_held_only_while_playing(void)
{
    TEST_ASSERT_FALSE(fake_pm_locked());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_open(RATE, 32, 2, 0));
    TEST_ASSERT_FALSE(fake_pm_locked());
    play();
    TEST_ASSERT_TRUE(fake_pm_locked());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(true));
    TEST_ASSERT_FALSE(fake_pm_locked());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_pause(false));
    TEST_ASSERT_TRUE(fake_pm_locked());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_close());
    TEST_ASSERT_FALSE(fake_pm_locked());
}

static void a_stopped_clock_faults_once_and_restart_continues(void)
{
    play();
    fake_set_clock(false);
    size_t heard = fake_frames();
    size_t left = audio_buffered_frames();
    fake_step(1); // the block in hand is kept, the write times out
    audio_monitor_step(aka_audio_port_now_ms());
    TEST_ASSERT_EQUAL(0, fake_fault_count()); // 100 ms is not yet a fault
    for (int i = 0; i < 10; i++) {
        fake_step(1);
        audio_monitor_step(aka_audio_port_now_ms());
    }
    TEST_ASSERT_EQUAL(1, fake_fault_count());
    TEST_ASSERT_EQUAL(AKA_AUDIO_FAULT_CLOCK_STOPPED, fake_last_fault().reason);
    TEST_ASSERT_EQUAL(heard, fake_frames());

    fake_set_clock(true);
    fake_forget_calls();
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_restart());
    TEST_ASSERT_EQUAL_STRING("mute=1 delay=10 i2s_close dac_restart "
                             "mute=1 format=48000/32 i2s_open delay=10 mute=0",
                             fake_calls());
    TEST_ASSERT_TRUE(audio_state.active);
    TEST_ASSERT_TRUE(fake_pm_locked());
    fake_play_out();
    // All but the block that was stuck, in order, from the ring buffer.
    TEST_ASSERT_EQUAL(heard + left - 480, fake_frames());
    TEST_ASSERT_EQUAL_INT32(frames[2 * (FRAMES - 1)], fake_capture()[2 * (fake_frames() - 1)]);
}

static void a_failed_restart_stays_silent(void)
{
    play();
    fake_fail_restart(ESP_FAIL);
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_audio_restart());
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 480, 0));
    TEST_ASSERT_FALSE(audio_state.active);
    fake_fail_restart(ESP_OK);
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_restart());
    TEST_ASSERT_TRUE(audio_state.active);
}

static void a_clock_that_stops_during_a_drain_faults_and_is_cut(void)
{
    play();
    fake_set_clock(false);
    fake_set_monitoring(true);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, aka_audio_close());
    TEST_ASSERT_EQUAL(1, fake_fault_count());
    TEST_ASSERT_EQUAL(AKA_AUDIO_FAULT_CLOCK_STOPPED, fake_last_fault().reason);
    TEST_ASSERT_FALSE(audio_state.active);
    TEST_ASSERT_FALSE(fake_pm_locked());
}

static void shutdown_fades_out_and_mutes(void)
{
    play();
    fake_forget_calls();
    size_t before = fake_frames();
    aka_shutdown_run(1000);
    TEST_ASSERT_FALSE(audio_state.active);
    TEST_ASSERT_FALSE(fake_pm_locked());
    TEST_ASSERT_EQUAL_STRING("mute=1 delay=10 i2s_close", fake_calls());
    const int32_t *out = fake_capture();
    // The ramp starts one step below full level.
    TEST_ASSERT_INT32_WITHIN(frames[2 * before] / 500, frames[2 * before], out[2 * before]);
    TEST_ASSERT_TRUE(out[2 * (before + 480)] < frames[2 * (before + 480)] * 6 / 10);
    TEST_ASSERT_EQUAL_INT32(0, out[2 * (before + 959)]);
    for (size_t i = before + 960; i < fake_frames(); i++) {
        TEST_ASSERT_EQUAL_INT32(0, out[2 * i]);
    }
    // A late write does not start the output again.
    TEST_ASSERT_EQUAL(ESP_OK, aka_audio_write(frames, 480, 0));
    TEST_ASSERT_FALSE(audio_state.active);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(locks_are_held_only_while_playing);
    RUN_TEST(a_stopped_clock_faults_once_and_restart_continues);
    RUN_TEST(a_failed_restart_stays_silent);
    RUN_TEST(a_clock_that_stops_during_a_drain_faults_and_is_cut);
    RUN_TEST(shutdown_fades_out_and_mutes);
    return UNITY_END();
}
