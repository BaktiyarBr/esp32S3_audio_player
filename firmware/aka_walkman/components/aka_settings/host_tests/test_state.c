// The queue file, what is saved while playing, and resume (FR-2, FR-3, E-8).
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_player_priv.h"
#include "aka_settings.h"
#include "aka_settings_priv.h"
#include "fake_settings.h"
#include "host_log.h"
#include "unity.h"

static char files[3][240]; // three tracks that are there

void setUp(void)
{
    fake_store_reset();
    fake_devices_reset();
    fake_play_reset();
    aka_settings_store_reset();
    aka_settings_state_reset();
    aka_host_log_reset();
    for (int i = 0; i < 3; i++) {
        snprintf(files[i], sizeof(files[i]), "%s/%d.flac", fake_store.queue_dir, i);
        FILE *file = fopen(files[i], "w");
        TEST_ASSERT_NOT_NULL(file);
        fclose(file);
    }
}

void tearDown(void) {}

static void queue_all(void)
{
    for (int i = 0; i < 3; i++) {
        aka_queue_entry_t entry = {0};
        strcpy(entry.path, files[i]);
        TEST_ASSERT_EQUAL(ESP_OK, aka_queue_append(&entry));
    }
}

// A power cycle: RAM is lost, NVS and the card are not.
static void restart(void)
{
    fake_play_reset();
    aka_settings_store_reset();
    aka_settings_state_reset();
    aka_host_log_reset();
}

static int32_t stored(const char *key)
{
    return aka_settings_int(key, -100);
}

static void test_saves_while_playing_every_10_s_and_on_pause(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[0]));
    aka_settings_state_tick(500);
    aka_settings_state_tick(1000); // there at two ticks: a new track
    fake_play.session.position_ms = 4000;
    aka_settings_state_tick(5000);
    TEST_ASSERT_EQUAL(0, stored("pos_ms")); // not due yet
    fake_play.session.position_ms = 12000;
    aka_settings_state_tick(11000);
    TEST_ASSERT_EQUAL(12000, stored("pos_ms"));

    fake_play.session.position_ms = 13000;
    aka_player_pause();
    aka_settings_state_tick(11500);
    TEST_ASSERT_EQUAL(13000, stored("pos_ms"));
    TEST_ASSERT_EQUAL(-1, stored("track"));
    char path[256];
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_get_str("path", path, sizeof(path)));
    TEST_ASSERT_EQUAL_STRING(files[0], path);
}

static void test_a_stopped_player_keeps_what_was_saved(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[0]));
    fake_play.session.position_ms = 8000;
    aka_settings_state_save();
    aka_player_stop();
    fake_play.session.position_ms = 0;
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(8000, stored("pos_ms"));

    restart(); // nothing played since boot: the shutdown handler changes nothing
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(8000, stored("pos_ms"));
}

static void test_another_source_and_a_stream_are_not_saved(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[0]));
    fake_play.session.position_ms = 8000;
    aka_settings_state_save();
    strcpy(fake_play.session.source, "airplay");
    fake_play.session.position_ms = 99000;
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(8000, stored("pos_ms"));

    strcpy(fake_play.session.source, "local");
    aka_settings_file_started(NULL); // a byte source
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(8000, stored("pos_ms"));
}

static void test_resume_of_a_file_is_paused_silent_and_at_the_position(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[1]));
    fake_play.session.position_ms = 6000;
    aka_settings_state_save();
    restart();

    aka_settings_resume();

    TEST_ASSERT_EQUAL_STRING(files[1], fake_play.loaded);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake_play.session.state);
    TEST_ASSERT_EQUAL(6000, fake_play.session.position_ms);
    TEST_ASSERT_FALSE(fake_play.heard);
    TEST_ASSERT_FALSE(fake_play.silent); // the real output is back
    char expected[300];
    snprintf(expected, sizeof(expected), "settings: resume file=%s pos_ms=6000\n", files[1]);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), expected));
}

static void test_resume_restores_the_queue_and_the_entry(void)
{
    queue_all();
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play_queue());
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_next());
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_next());
    fake_play.session.position_ms = 3000;
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(2, stored("track"));
    restart();

    aka_settings_resume();

    TEST_ASSERT_EQUAL(3, aka_queue_length());
    TEST_ASSERT_EQUAL(2, aka_queue_current());
    TEST_ASSERT_EQUAL_STRING(files[2], fake_play.loaded);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake_play.session.state);
    TEST_ASSERT_EQUAL(3000, fake_play.session.position_ms);
    TEST_ASSERT_FALSE(fake_play.heard);
}

static void test_resume_with_shuffle_keeps_the_current_entry(void)
{
    queue_all();
    aka_player_play_queue();
    aka_player_next();
    aka_settings_state_save();
    restart();
    aka_queue_set_shuffle(true, 7); // as the saved setting is applied at boot

    aka_settings_resume();

    TEST_ASSERT_TRUE(aka_queue_shuffle());
    TEST_ASSERT_EQUAL(1, aka_queue_current());
}

static void test_a_missing_file_skips_resume(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[0]));
    aka_settings_state_save();
    restart();
    TEST_ASSERT_EQUAL(0, remove(files[0]));

    aka_settings_resume();

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "settings: resume skipped"));
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake_play.session.state);
}

static void test_a_file_that_does_not_play_is_left_stopped(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[0]));
    aka_settings_state_save();
    restart();
    fake_play.play_error = ESP_FAIL;

    aka_settings_resume();

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "settings: resume skipped"));
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake_play.session.state);
    TEST_ASSERT_FALSE(fake_play.silent);
}

static void test_resume_off_does_nothing(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play(files[0]));
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_record_int("resume", 0));
    restart();

    aka_settings_resume();

    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake_play.session.state);
    TEST_ASSERT_EQUAL_STRING("", aka_host_log_text());
}

static void test_a_long_queue_is_saved_around_the_current_entry(void)
{
    TEST_ASSERT_EQUAL(0, aka_settings_queue_window(200, 199));
    TEST_ASSERT_EQUAL(0, aka_settings_queue_window(1000, -1));
    TEST_ASSERT_EQUAL(0, aka_settings_queue_window(1000, 199));
    TEST_ASSERT_EQUAL(100, aka_settings_queue_window(1000, 200));
    TEST_ASSERT_EQUAL(800, aka_settings_queue_window(1000, 999));
    TEST_ASSERT_EQUAL(50, aka_settings_queue_window(250, 249));
}

static void test_the_queue_file_keeps_cue_entries_and_at_most_200(void)
{
    aka_queue_entry_t cue = {
        .path = "/sdcard/a b.flac", .cue_track = 3, .start_ms = 1000, .end_ms = 2000};
    TEST_ASSERT_EQUAL(ESP_OK, aka_queue_append(&cue));
    for (int i = 0; i < 250; i++) {
        aka_queue_entry_t entry = {0};
        snprintf(entry.path, sizeof(entry.path), "/sdcard/%d.mp3", i);
        TEST_ASSERT_EQUAL(ESP_OK, aka_queue_append(&entry));
    }
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_queue_write(fake_store.queue_dir, 0));
    aka_queue_clear();

    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_queue_read(fake_store.queue_dir));

    TEST_ASSERT_EQUAL(200, aka_queue_length());
    aka_queue_entry_t back;
    TEST_ASSERT_EQUAL(ESP_OK, aka_queue_get(0, &back));
    TEST_ASSERT_EQUAL_STRING(cue.path, back.path);
    TEST_ASSERT_EQUAL(3, back.cue_track);
    TEST_ASSERT_EQUAL(1000, back.start_ms);
    TEST_ASSERT_EQUAL(2000, back.end_ms);
}

static void test_a_damaged_queue_file_gives_the_lines_that_are_whole(void)
{
    char name[240];
    snprintf(name, sizeof(name), "%s/queue.txt", fake_store.queue_dir);
    FILE *file = fopen(name, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs("\n", file);
    for (int i = 0; i < 700; i++) {
        fputc('x', file); // far longer than a path
    }
    fputs("\n/sdcard/bad.flac\tzz\n/sdcard/good.flac\n", file);
    fclose(file);

    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_queue_read(fake_store.queue_dir));

    TEST_ASSERT_EQUAL(1, aka_queue_length());
}

static void test_an_empty_queue_at_boot_does_not_replace_the_saved_one(void)
{
    queue_all();
    aka_settings_state_save();
    restart();
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_queue_read(fake_store.queue_dir));
    TEST_ASSERT_EQUAL(3, aka_queue_length());

    aka_settings_state_save(); // seen now, so a clear is the user's
    aka_queue_clear();
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_queue_read(fake_store.queue_dir));
    TEST_ASSERT_EQUAL(0, aka_queue_length());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_saves_while_playing_every_10_s_and_on_pause);
    RUN_TEST(test_a_stopped_player_keeps_what_was_saved);
    RUN_TEST(test_another_source_and_a_stream_are_not_saved);
    RUN_TEST(test_resume_of_a_file_is_paused_silent_and_at_the_position);
    RUN_TEST(test_resume_restores_the_queue_and_the_entry);
    RUN_TEST(test_resume_with_shuffle_keeps_the_current_entry);
    RUN_TEST(test_a_missing_file_skips_resume);
    RUN_TEST(test_a_file_that_does_not_play_is_left_stopped);
    RUN_TEST(test_resume_off_does_nothing);
    RUN_TEST(test_a_long_queue_is_saved_around_the_current_entry);
    RUN_TEST(test_the_queue_file_keeps_cue_entries_and_at_most_200);
    RUN_TEST(test_a_damaged_queue_file_gives_the_lines_that_are_whole);
    RUN_TEST(test_an_empty_queue_at_boot_does_not_replace_the_saved_one);
    return UNITY_END();
}
