// The lyrics of what plays: loading on change, the current line, seeks, CUE
// tracks and the console's report.
#include <string.h>

#include "aka_console.h"
#include "fake_lyrics.h"
#include "host_log.h"
#include "unity.h"

#define DURATION_MS 120000
#define SOON_MS 40

static const char LRC[] = "[00:00.00]Line 0\n[00:02.00]Line 1\n[00:04.00]Line 2\n"
                          "[00:06.00]Line 3\n[00:08.00]Line 4\n";

static aka_console_cmd_t *command;
static int watched;

// The console, as far as the command needs it.
void aka_console_register(aka_console_cmd_t *node)
{
    command = node;
}

esp_err_t aka_console_fail(const char *format, ...)
{
    (void)format;
    return ESP_FAIL;
}

void setUp(void)
{
    fake_lyrics_reset();
    aka_host_log_reset();
    watched = 0;
    fake_lyrics_file("a.lrc", LRC, strlen(LRC));
    fake_lyrics_file("b.lrc", "[00:00.00]Other\n", 16);
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_INT(0, fake_lyrics.locked);
}

static uint32_t step(void)
{
    fake_lyrics.now_ms += SOON_MS;
    return aka_lyrics_step(fake_lyrics.now_ms);
}

static uint32_t changed(void)
{
    aka_lyrics_changed(true);
    return step();
}

static const char *report(void)
{
    static char text[1024];
    aka_lyrics_report(text, sizeof(text));
    return text;
}

static void test_nothing_plays(void)
{
    TEST_ASSERT_EQUAL_UINT32(AKA_LYRICS_WAIT_FOREVER, changed());

    TEST_ASSERT_EQUAL_STRING("lyrics: src=none lines=0\n", report());
}

static void test_the_current_line_follows_the_position_and_seeks(void)
{
    fake_lyrics_play("a.flac", 6000 + AKA_LYRICS_OUTPUT_DELAY_MS, DURATION_MS);
    changed();
    TEST_ASSERT_EQUAL_STRING("lyrics: src=lrc lines=5\nlyrics: line=4 ms=6000 text=Line 3\n",
                             report());

    fake_lyrics.session.position_ms = 2100;
    step();
    fake_lyrics.session.position_ms = 8100;
    step();

    const char *log = aka_host_log_text();
    const char *back = strstr(log, "line=2/5 ms=2000 text=Line 1\n");
    TEST_ASSERT_NOT_NULL(back);
    TEST_ASSERT_NOT_NULL(strstr(back, "line=5/5 ms=8000 text=Line 4\n"));
}

static void test_a_line_starts_when_it_is_heard(void)
{
    fake_lyrics_play("a.flac", 2000 + AKA_LYRICS_OUTPUT_DELAY_MS - 1, DURATION_MS);
    changed();
    aka_lyrics_view_t view;
    aka_lyrics_lock(&view);
    TEST_ASSERT_EQUAL_INT(0, view.line);
    aka_lyrics_unlock();

    fake_lyrics.session.position_ms++;
    aka_lyrics_lock(&view);
    TEST_ASSERT_EQUAL_INT(1, view.line);
    aka_lyrics_unlock();
}

static void test_another_track_and_the_end_of_playback(void)
{
    fake_lyrics_play("a.flac", 100, DURATION_MS);
    changed();

    fake_lyrics_play("b.flac", 100, DURATION_MS);
    changed();
    TEST_ASSERT_NOT_NULL(strstr(report(), "lines=1\n"));
    TEST_ASSERT_NOT_NULL(strstr(report(), "text=Other\n"));

    fake_lyrics_play("c.flac", 100, DURATION_MS);
    changed();
    TEST_ASSERT_EQUAL_STRING("lyrics: src=none lines=0\n", report());

    fake_lyrics_stop();
    TEST_ASSERT_EQUAL_UINT32(AKA_LYRICS_WAIT_FOREVER, changed());
    TEST_ASSERT_EQUAL_STRING("lyrics: src=none lines=0\n", report());
}

static void test_another_session_hides_the_players_lyrics(void)
{
    fake_lyrics_play("a.flac", 100, DURATION_MS);
    changed();

    strcpy(fake_lyrics.session.source, "airplay");

    TEST_ASSERT_EQUAL_STRING("lyrics: src=none lines=0\n", report());
}

// The queue's current entry is CUE track `number` of a.flac, from `start_ms`.
static void queue_on_cue_track(uint16_t number, uint32_t start_ms)
{
    fake_lyrics.queue_current = 0;
    strcpy(fake_lyrics.queue_entry.path, "a.flac");
    fake_lyrics.queue_entry.cue_track = number;
    fake_lyrics.queue_entry.start_ms = start_ms;
}

static void hear(const char *title)
{
    strcpy(fake_lyrics.session.title, title);
}

static void assert_current(const char *text)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(report(), text), text);
}

static void test_a_cue_track_uses_the_times_of_its_file(void)
{
    queue_on_cue_track(2, 4000);
    fake_lyrics_play("a.flac", 2100, DURATION_MS);
    hear("a #2");

    changed();
    assert_current("text=Line 3\n");

    // The queue is cleared, or has moved on to a track that is not heard yet.
    fake_lyrics.queue_current = -1;
    step();
    assert_current("text=Line 3\n");
    queue_on_cue_track(3, 6000);
    step();
    assert_current("text=Line 3\n");

    changed(); // now it is heard
    assert_current("text=Line 4\n");
}

static void test_a_cue_track_whose_event_is_lost_is_still_looked_up(void)
{
    queue_on_cue_track(2, 4000);
    fake_lyrics_play("a.flac", 2100, DURATION_MS);
    hear("a #2");
    changed();

    queue_on_cue_track(3, 6000);
    hear("a #3"); // and no event
    step();
    assert_current("text=Line 4\n");

    // A long name leaves no room for the number: the lengths differ.
    queue_on_cue_track(4, 2000);
    fake_lyrics.session.duration_ms = DURATION_MS - 1;
    step();
    assert_current("text=Line 2\n");
}

static void test_how_long_the_task_sleeps(void)
{
    fake_lyrics_play("a.flac", 100, DURATION_MS);
    TEST_ASSERT_EQUAL_UINT32(200, changed()); // synced: followed for the log

    fake_lyrics.session.state = AKA_SESSION_PAUSED;
    TEST_ASSERT_EQUAL_UINT32(AKA_LYRICS_WAIT_FOREVER, step());

    fake_lyrics_play("c.flac", 100, DURATION_MS);
    TEST_ASSERT_EQUAL_UINT32(AKA_LYRICS_WAIT_FOREVER, changed());
}

static void count_watch(void)
{
    watched++;
}

static void test_a_watcher_is_called_and_finds_a_change_without_an_event(void)
{
    aka_lyrics_watch(count_watch);
    TEST_ASSERT_EQUAL_UINT32(30, step());
    TEST_ASSERT_EQUAL_INT(1, watched);

    fake_lyrics_play("a.flac", 100, DURATION_MS);
    fake_lyrics.now_ms += 1000; // the path is asked again after a second
    step();

    TEST_ASSERT_NOT_NULL(strstr(report(), "src=lrc"));
}

static void test_the_path_is_not_asked_without_reason(void)
{
    fake_lyrics_play("a.flac", 100, DURATION_MS);
    changed();
    const int asked = fake_lyrics.path_asked;

    fake_lyrics.now_ms += 5000;
    step();

    TEST_ASSERT_EQUAL_INT(asked, fake_lyrics.path_asked);
}

static void test_the_command_waits_until_the_task_has_looked(void)
{
    fake_lyrics_play("a.flac", 100, DURATION_MS);
    char *argv[] = {"lyrics", NULL};

    TEST_ASSERT_EQUAL_INT(ESP_OK, command->fn(1, argv));

    TEST_ASSERT_NOT_NULL(strstr(report(), "src=lrc lines=5"));
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, command->fn(2, argv));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_plays);
    RUN_TEST(test_the_current_line_follows_the_position_and_seeks);
    RUN_TEST(test_a_line_starts_when_it_is_heard);
    RUN_TEST(test_another_track_and_the_end_of_playback);
    RUN_TEST(test_another_session_hides_the_players_lyrics);
    RUN_TEST(test_a_cue_track_uses_the_times_of_its_file);
    RUN_TEST(test_a_cue_track_whose_event_is_lost_is_still_looked_up);
    RUN_TEST(test_how_long_the_task_sleeps);
    RUN_TEST(test_a_watcher_is_called_and_finds_a_change_without_an_event);
    RUN_TEST(test_the_path_is_not_asked_without_reason);
    RUN_TEST(test_the_command_waits_until_the_task_has_looked);
    return UNITY_END();
}
