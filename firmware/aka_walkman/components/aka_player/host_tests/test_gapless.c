// Joining the tracks of the queue: the next one opened ahead, fed in behind the
// current one, and everything the user can do in the meantime.
#include <dirent.h>
#include <stdio.h>
#include <string.h>

#include "aka_player.h"
#include "audio_files.h"
#include "fake_player.h"
#include "host_log.h"
#include "unity.h"

#define RATE 44100u
#define SECOND RATE
#define SHORT_FRAMES 8000u
#define LEFT(i) ((int32_t)((uint32_t)((i) & 0xffff) << 16))
#define STEP_MS 5
#define STOP_MS 60 // what the fake output takes to stop

static blob_t blob;

static void queue(const char *path)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

static const char *logged(const char *line)
{
    const char *found = strstr(aka_host_log_text(), line);
    TEST_ASSERT_NOT_NULL_MESSAGE(found, line);
    return found;
}

static void not_logged(const char *line)
{
    TEST_ASSERT_NULL_MESSAGE(strstr(aka_host_log_text(), line), line);
}

static size_t times_logged(const char *line)
{
    size_t count = 0;
    for (const char *at = aka_host_log_text(); (at = strstr(at, line)) != NULL; at++) {
        count++;
    }
    return count;
}

static aka_session_info_t now_playing(void)
{
    aka_session_info_t info;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_info(&info));
    return info;
}

// Lets it play until more than `frames` have gone into the ring buffer.
static void run_until_written(uint64_t frames)
{
    for (int i = 0; i < 100000 && fake_audio.written <= frames; i++) {
        fake_run(STEP_MS);
    }
    TEST_ASSERT_TRUE(fake_audio.written > frames);
}

// Two tracks of `frames` in the queue, playing, the second one already in the
// ring buffer while the first is still heard.
static void play_into_the_join(uint32_t frames)
{
    queue(fake_wav("a.wav", 2, RATE, frames));
    queue(fake_wav("b.wav", 2, RATE, frames));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    run_until_written(frames);
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
}

static size_t open_files(void)
{
    DIR *dir = opendir("/proc/self/fd");
    TEST_ASSERT_NOT_NULL(dir);
    size_t count = 0;
    while (readdir(dir) != NULL) {
        count++;
    }
    closedir(dir);
    return count;
}

void setUp(void)
{
    fake_reset();
}

void tearDown(void)
{
}

// ---------------- the join ----------------

static void test_the_same_format_joins_without_a_gap(void)
{
    queue(fake_wav("a.wav", 2, RATE, SHORT_FRAMES));
    queue(fake_wav("b.wav", 2, RATE, SHORT_FRAMES));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_queue());
    fake_run(5000);
    TEST_ASSERT_EQUAL_UINT32(2 * SHORT_FRAMES, fake_audio.written);
    for (uint32_t i = 0; i < SHORT_FRAMES; i++) {
        TEST_ASSERT_EQUAL_INT32(LEFT(i), fake_audio.capture[2 * i]);
        TEST_ASSERT_EQUAL_INT32(LEFT(i), fake_audio.capture[2 * (SHORT_FRAMES + i)]);
    }
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.closes);
    TEST_ASSERT_EQUAL_INT(0, fake_audio.flushes);
    const char *end_a = logged("play: end file=player_a.wav\n");
    TEST_ASSERT_TRUE(logged("play: start file=player_b.wav") > end_a);
    TEST_ASSERT_TRUE(logged("play: queue end\n") > logged("play: end file=player_b.wav\n"));
    not_logged("gap_ms");
    TEST_ASSERT_EQUAL_UINT32(2, fake_events_of(AKA_EVENT_PLAY_TRACK_CHANGED));
    TEST_ASSERT_EQUAL_UINT32(1, fake_events_of(AKA_EVENT_PLAY_STARTED));
}

static void test_three_long_tracks_join(void)
{
    queue(fake_wav("a.wav", 2, RATE, 8 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, 8 * SECOND));
    queue(fake_wav("c.wav", 2, RATE, 8 * SECOND));
    aka_player_play_queue();
    fake_run(60000);
    TEST_ASSERT_EQUAL_UINT32(24 * SECOND, fake_audio.written);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens);
    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_UINT32(3, times_logged("play: end file="));
}

static void test_the_next_track_is_open_three_seconds_before_the_end(void)
{
    queue(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    const char *next = fake_wav("b.wav", 2, RATE, SHORT_FRAMES);
    queue(next);
    aka_player_play_queue();
    fake_run(7000);
    remove(next); // it can only play if it is open by now
    fake_run(10000);
    logged("play: start file=player_b.wav");
    not_logged("play: error");
    TEST_ASSERT_EQUAL_UINT32(10 * SECOND + SHORT_FRAMES, fake_audio.written);
}

static void test_the_track_changes_when_it_is_heard(void)
{
    play_into_the_join(3 * SECOND);
    TEST_ASSERT_UINT32_WITHIN(600, 2750, now_playing().position_ms);
    TEST_ASSERT_EQUAL_INT(0, aka_queue_current());
    not_logged("play: start file=player_b.wav");
    fake_run(600);
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);
    TEST_ASSERT_EQUAL_INT(1, aka_queue_current());
    TEST_ASSERT_UINT32_WITHIN(150, 100, now_playing().position_ms);
}

static void test_repeat_one_joins_the_track_to_itself(void)
{
    aka_queue_set_repeat(AKA_REPEAT_ONE);
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    fake_run(3500);
    TEST_ASSERT_TRUE(fake_audio.written > 3 * SECOND);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens);
    TEST_ASSERT_EQUAL_INT(0, fake_audio.closes);
    aka_player_stop();
}

// ---------------- where there is no join ----------------

static void test_another_rate_starts_anew_and_logs_the_gap(void)
{
    fake_audio.stop_ms = STOP_MS;
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    queue(fake_wav("c.wav", 2, 48000, SECOND));
    aka_player_play_queue();
    fake_run(5000);
    TEST_ASSERT_EQUAL_INT(2, fake_audio.opens);
    logged("play: gap_ms=60\n");
    TEST_ASSERT_EQUAL_UINT32(1, times_logged("gap_ms="));
}

static void test_gapless_off_starts_every_track_anew(void)
{
    fake_audio.stop_ms = STOP_MS;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_set_gapless(false));
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    const char *next = fake_wav("b.wav", 2, RATE, SECOND);
    queue(next);
    aka_player_play_queue();
    fake_run(5000);
    TEST_ASSERT_EQUAL_INT(2, fake_audio.opens);
    TEST_ASSERT_EQUAL_INT(2, fake_audio.closes);
    logged("play: gap_ms=60\n");
}

static void test_turning_gapless_off_drops_the_track_opened_ahead(void)
{
    const size_t before = open_files();
    queue(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    fake_run(7000);
    TEST_ASSERT_EQUAL_UINT32(before + 2, open_files());
    aka_player_set_gapless(false);
    TEST_ASSERT_EQUAL_UINT32(before + 1, open_files());
    aka_player_stop();
    TEST_ASSERT_EQUAL_UINT32(before, open_files());
}

// ---------------- a bad next entry ----------------

static const char *junk(const char *name)
{
    blob.len = 0;
    put(&blob, "not audio at all, not even close", 32);
    return save(name, &blob);
}

static void test_a_next_entry_that_will_not_open_is_skipped(void)
{
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    queue(junk("bad.flac"));
    queue(fake_wav("c.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    fake_run(10000);
    const char *end_a = logged("play: end file=player_a.wav\n");
    const char *error = logged("play: error file=./bad.flac\n");
    TEST_ASSERT_TRUE(error > end_a);
    TEST_ASSERT_TRUE(logged("play: start file=player_c.wav") > error);
    TEST_ASSERT_EQUAL_UINT32(1, times_logged("next not ready file=./bad.flac"));
    TEST_ASSERT_EQUAL_UINT32(2 * SECOND, fake_audio.written);
}

static void test_damage_in_a_joined_track_is_told_when_it_is_heard(void)
{
    static uint8_t samples[40000];
    blob.len = 0;
    make_aiff(&blob, 2, RATE, 16, NULL, samples, sizeof(samples), sizeof(samples) / 4);
    blob.len -= sizeof(samples) / 2; // the file ends before the samples do
    queue(fake_wav("a.wav", 2, RATE, SECOND));
    queue(save("cut.aiff", &blob));
    queue(fake_wav("c.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    fake_run(10000);
    const char *start = logged("play: start file=./cut.aiff");
    const char *error = logged("play: error file=./cut.aiff\n");
    TEST_ASSERT_TRUE(start > logged("play: end file=player_a.wav\n"));
    TEST_ASSERT_TRUE(error > start);
    TEST_ASSERT_TRUE(logged("play: start file=player_c.wav") > error);
    not_logged("play: error file=player_a.wav");
    not_logged("play: end file=./cut.aiff");
}

// ---------------- commands while the next one is open or joined ----------------

static void test_skipping_over_the_track_opened_ahead_leaks_nothing(void)
{
    const size_t before = open_files();
    queue(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, 10 * SECOND));
    queue(fake_wav("c.wav", 2, RATE, 10 * SECOND));
    aka_player_play_queue();
    fake_run(7000);
    TEST_ASSERT_EQUAL_UINT32(before + 2, open_files());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);
    TEST_ASSERT_UINT32_WITHIN(50, 0, now_playing().position_ms);
    TEST_ASSERT_EQUAL_UINT32(before + 1, open_files());
    fake_run(7000);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play(fake_wav("d.wav", 2, RATE, SECOND)));
    TEST_ASSERT_EQUAL_UINT32(before + 1, open_files());
    aka_player_stop();
    TEST_ASSERT_EQUAL_UINT32(before, open_files());
}

static void test_next_in_the_join_starts_that_track_from_its_start(void)
{
    const size_t before = open_files();
    play_into_the_join(3 * SECOND);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_next());
    TEST_ASSERT_EQUAL_STRING("player_b", now_playing().title);
    TEST_ASSERT_UINT32_WITHIN(50, 0, now_playing().position_ms);
    TEST_ASSERT_EQUAL_UINT32(before + 1, open_files());
    const uint64_t written = fake_audio.written;
    fake_run(10000);
    TEST_ASSERT_TRUE(fake_audio.written > written);
    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_UINT32(before, open_files());
}

static void test_seek_in_the_join_stays_in_the_heard_track(void)
{
    play_into_the_join(3 * SECOND);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_seek(1000));
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
    TEST_ASSERT_UINT32_WITHIN(50, 1000, now_playing().position_ms);
    fake_run(10000);
    logged("play: end file=player_a.wav\n");
    logged("play: start file=player_b.wav");
    logged("play: queue end\n");
    TEST_ASSERT_EQUAL_UINT32(1, times_logged("play: start file=player_b.wav"));
}

static void test_prev_in_the_join_restarts_the_heard_track(void)
{
    play_into_the_join(5 * SECOND); // more than 3 s of it are heard
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_prev());
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
    TEST_ASSERT_UINT32_WITHIN(50, 0, now_playing().position_ms);
}

static void test_stop_in_the_join_closes_both_tracks(void)
{
    const size_t before = open_files();
    play_into_the_join(3 * SECOND);
    TEST_ASSERT_EQUAL_UINT32(before + 2, open_files());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_stop());
    TEST_ASSERT_EQUAL_UINT32(before, open_files());
    not_logged("play: start file=player_b.wav");
}

static void test_pause_in_the_join_keeps_it(void)
{
    play_into_the_join(3 * SECOND);
    aka_player_pause();
    fake_run(5000);
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title);
    aka_player_resume();
    fake_run(10000);
    TEST_ASSERT_EQUAL_UINT32(6 * SECOND, fake_audio.written);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens);
    logged("play: queue end\n");
}

static void test_a_queue_changed_in_the_join_is_obeyed(void)
{
    queue(fake_wav("a.wav", 2, RATE, 3 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, 3 * SECOND));
    queue(fake_wav("c.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    run_until_written(3 * SECOND);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_remove(1));
    fake_run(10000);
    not_logged("play: start file=player_b.wav");
    logged("play: start file=player_c.wav");
    logged("play: queue end\n");
}

static void test_a_queue_changed_before_the_join_is_obeyed(void)
{
    queue(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, SECOND));
    aka_player_play_queue();
    fake_run(7000);
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", fake_wav("c.wav", 2, RATE, SECOND));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_insert_next(&entry));
    fake_run(20000);
    const char *c = logged("play: start file=player_c.wav");
    TEST_ASSERT_TRUE(logged("play: start file=player_b.wav") > c);
    TEST_ASSERT_EQUAL_UINT32(12 * SECOND, fake_audio.written);
    TEST_ASSERT_EQUAL_INT(1, fake_audio.opens);
}

// ---------------- what a transform can know (for ticket 019) ----------------

// Every call of the transform: the track it was told and how many frames.
#define CALLS_MAX 512

static struct {
    uint32_t track;
    size_t frames;
    int32_t first; // of the frames it was given
    char path[64];
} calls[CALLS_MAX];
static size_t call_count;

static size_t note_track(void *ctx, const int32_t *in, size_t n, int32_t *out, size_t out_max)
{
    (void)ctx;
    (void)out_max;
    TEST_ASSERT_TRUE(call_count < CALLS_MAX);
    uint32_t track = 0;
    const char *path = aka_player_transform_path(&track);
    calls[call_count].track = track;
    calls[call_count].frames = n;
    calls[call_count].first = n > 0 ? in[0] : -1;
    snprintf(calls[call_count].path, sizeof(calls[0].path), "%s", path != NULL ? path : "-");
    call_count++;
    memcpy(out, in, 2 * n * sizeof(*in));
    return n;
}

static void test_a_transform_is_told_the_new_track_exactly_at_the_join(void)
{
    call_count = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_set_transform(note_track, NULL));
    queue(fake_wav("a.wav", 2, RATE, 3 * SECOND));
    queue(fake_wav("b.wav", 2, RATE, 3 * SECOND));
    aka_player_play_queue();
    run_until_written(3 * SECOND);
    TEST_ASSERT_EQUAL_STRING("player_a", now_playing().title); // still heard,
    TEST_ASSERT_EQUAL_STRING("player_b.wav", calls[call_count - 1].path); // b is fed
    fake_run(10000);

    size_t a_frames = 0;
    size_t i = 0;
    for (; i < call_count && calls[i].track == calls[0].track; i++) {
        TEST_ASSERT_EQUAL_STRING("player_a.wav", calls[i].path);
        a_frames += calls[i].frames;
    }
    TEST_ASSERT_EQUAL_UINT32(3 * SECOND, a_frames);
    TEST_ASSERT_TRUE(i < call_count);
    TEST_ASSERT_EQUAL_INT32(LEFT(0), calls[i].first);
    const uint32_t second = calls[i].track;
    for (; i < call_count; i++) {
        TEST_ASSERT_EQUAL_UINT32(second, calls[i].track);
        TEST_ASSERT_EQUAL_STRING("player_b.wav", calls[i].path);
    }
}

static void test_a_transform_is_told_a_single_file_and_a_seek_keeps_the_number(void)
{
    call_count = 0;
    aka_player_set_transform(note_track, NULL);
    aka_player_play(fake_wav("a.wav", 2, RATE, 10 * SECOND));
    const uint32_t track = calls[0].track;
    TEST_ASSERT_NOT_EQUAL(0, track);
    TEST_ASSERT_EQUAL_STRING("player_a.wav", calls[0].path);
    call_count = 0;
    aka_player_seek(5000);
    TEST_ASSERT_TRUE(call_count > 0);
    TEST_ASSERT_EQUAL_UINT32(track, calls[0].track);
    call_count = 0;
    aka_player_play(fake_wav("a.wav", 2, RATE, 10 * SECOND)); // anew
    TEST_ASSERT_NOT_EQUAL(track, calls[0].track);
    aka_player_stop();
}

static void test_a_transform_is_told_no_path_for_a_byte_source(void)
{
    static int16_t samples[2 * SHORT_FRAMES];
    blob.len = 0;
    make_wav(&blob, 2, RATE, 16, samples, sizeof(samples));
    call_count = 0;
    aka_player_set_transform(note_track, NULL);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_player_play_src(stream_of(&blob), "wav", NULL));
    TEST_ASSERT_EQUAL_STRING("-", calls[0].path);
    TEST_ASSERT_NOT_EQUAL(0, calls[0].track);
    aka_player_stop();
}

// ---------------- the volume of the local session (for ticket 019) ----------------

static int volume_seen;

static esp_err_t take_volume(void *ctx, int percent)
{
    *(int *)ctx = percent;
    return percent <= 100 ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static void test_volume_goes_to_the_registered_handler(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                          aka_session_cmd(AKA_SESSION_CMD_VOLUME, 40));
    aka_player_set_volume_handler(take_volume, &volume_seen);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_session_cmd(AKA_SESSION_CMD_VOLUME, 40));
    TEST_ASSERT_EQUAL_INT(40, volume_seen);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_ARG, aka_session_cmd(AKA_SESSION_CMD_VOLUME, 101));
    aka_player_set_volume_handler(NULL, NULL);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED,
                          aka_session_cmd(AKA_SESSION_CMD_VOLUME, 50));
    TEST_ASSERT_EQUAL_INT(101, volume_seen);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_same_format_joins_without_a_gap);
    RUN_TEST(test_three_long_tracks_join);
    RUN_TEST(test_the_next_track_is_open_three_seconds_before_the_end);
    RUN_TEST(test_the_track_changes_when_it_is_heard);
    RUN_TEST(test_repeat_one_joins_the_track_to_itself);
    RUN_TEST(test_another_rate_starts_anew_and_logs_the_gap);
    RUN_TEST(test_gapless_off_starts_every_track_anew);
    RUN_TEST(test_turning_gapless_off_drops_the_track_opened_ahead);
    RUN_TEST(test_a_next_entry_that_will_not_open_is_skipped);
    RUN_TEST(test_damage_in_a_joined_track_is_told_when_it_is_heard);
    RUN_TEST(test_skipping_over_the_track_opened_ahead_leaks_nothing);
    RUN_TEST(test_next_in_the_join_starts_that_track_from_its_start);
    RUN_TEST(test_seek_in_the_join_stays_in_the_heard_track);
    RUN_TEST(test_prev_in_the_join_restarts_the_heard_track);
    RUN_TEST(test_stop_in_the_join_closes_both_tracks);
    RUN_TEST(test_pause_in_the_join_keeps_it);
    RUN_TEST(test_a_queue_changed_in_the_join_is_obeyed);
    RUN_TEST(test_a_queue_changed_before_the_join_is_obeyed);
    RUN_TEST(test_a_transform_is_told_the_new_track_exactly_at_the_join);
    RUN_TEST(test_a_transform_is_told_a_single_file_and_a_seek_keeps_the_number);
    RUN_TEST(test_a_transform_is_told_no_path_for_a_byte_source);
    RUN_TEST(test_volume_goes_to_the_registered_handler);
    return UNITY_END();
}
