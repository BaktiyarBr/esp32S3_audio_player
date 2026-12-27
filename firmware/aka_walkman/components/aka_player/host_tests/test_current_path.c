// aka_player_current_path(): the file that is heard, through joins.
#include <stdio.h>
#include <string.h>

#include "aka_player.h"
#include "fake_player.h"
#include "unity.h"

#define RATE 44100u
#define SECOND RATE
#define TRACK_FRAMES (8 * SECOND)
#define STEP_MS 10

static char path[AKA_QUEUE_PATH_MAX];

static void queue(const char *file)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", file);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

static void assert_path(const char *expected)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_current_path(path, sizeof(path)));
    TEST_ASSERT_EQUAL_STRING(expected, path);
}

void setUp(void)
{
    fake_reset();
}

void tearDown(void)
{
}

static void test_nothing_plays(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE,
                          aka_player_current_path(path, sizeof(path)));
}

static void test_a_file_playing_paused_and_stopped(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(fake_wav("a.wav", 2, RATE, TRACK_FRAMES)));
    assert_path("player_a.wav");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_pause());
    assert_path("player_a.wav");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_STATE,
                          aka_player_current_path(path, sizeof(path)));
}

static void test_bad_arguments(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(fake_wav("a.wav", 2, RATE, TRACK_FRAMES)));
    char small[4] = "xyz";
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, aka_player_current_path(small, sizeof(small)));
    TEST_ASSERT_EQUAL_STRING("xyz", small);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_player_current_path(NULL, 10));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_player_current_path(path, 0));
}

static void test_the_heard_file_through_a_join(void)
{
    queue(fake_wav("a.wav", 2, RATE, TRACK_FRAMES));
    queue(fake_wav("b.wav", 2, RATE, TRACK_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    bool joined_before_heard = false;
    while (fake_audio.frames_out < TRACK_FRAMES + SECOND) {
        fake_run(STEP_MS);
        const bool b_heard = fake_audio.frames_out >= TRACK_FRAMES;
        joined_before_heard =
            joined_before_heard || (!b_heard && fake_audio.written > TRACK_FRAMES);
        assert_path(b_heard ? "player_b.wav" : "player_a.wav");
    }
    TEST_ASSERT_TRUE(joined_before_heard);
}

static void test_asking_does_not_wake_a_player_that_is_powering_off(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(fake_wav("a.wav", 2, RATE, TRACK_FRAMES)));
    const aka_player_cmd_t shutdown = {.op = AKA_PLAYER_OP_SHUTDOWN};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_port_call(&shutdown));
    const uint64_t written = fake_audio.written;
    assert_path("player_a.wav");
    fake_run(1000);
    TEST_ASSERT_EQUAL_UINT64(written, fake_audio.written);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_plays);
    RUN_TEST(test_a_file_playing_paused_and_stopped);
    RUN_TEST(test_bad_arguments);
    RUN_TEST(test_the_heard_file_through_a_join);
    RUN_TEST(test_asking_does_not_wake_a_player_that_is_powering_off);
    return UNITY_END();
}
