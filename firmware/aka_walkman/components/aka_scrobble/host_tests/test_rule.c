// When a play counts (E-1) and when it is submitted.
#include <string.h>

#include "aka_scrobble_rule.h"
#include "aka_scrobble_track.h"
#include "unity.h"

#define S 1000
#define MIN (60 * S)
#define NOW 1700000000

static aka_scrobble_track_t track;
static aka_scrobble_entry_t out;
static int64_t clock_ms;
static int recorded;
static bool fast;

void setUp(void)
{
    track = (aka_scrobble_track_t){0};
    clock_ms = 100 * S;
    recorded = 0;
    fast = false;
}

void tearDown(void) {}

static aka_scrobble_now_t now(void)
{
    return (aka_scrobble_now_t){.now_ms = clock_ms, .unix_now = NOW + clock_ms / S, .fast = fast};
}

static void step(bool playing)
{
    const aka_scrobble_now_t at = now();
    recorded += aka_scrobble_track_step(&track, playing, &at, &out) ? 1 : 0;
}

static void load(uint32_t duration_ms)
{
    aka_scrobble_entry_t meta = {.artist = "A", .title = "T", .album = "L"};
    const aka_scrobble_now_t at = now();
    aka_scrobble_track_new(&track, &meta, duration_ms, &at);
}

// Time passes in the steps of the task, playing or paused.
static void run(uint32_t ms, bool playing)
{
    step(playing);
    for (uint32_t done = 0; done < ms; done += 500) {
        clock_ms += 500;
        step(playing);
    }
}

static void test_a_20_s_track_never_counts(void)
{
    load(20 * S);
    run(20 * S, true);
    TEST_ASSERT_EQUAL(0, recorded);
}

static void test_a_track_of_exactly_30_s_never_counts(void)
{
    load(30 * S);
    run(30 * S, true);
    TEST_ASSERT_EQUAL(0, recorded);
}

static void test_a_3_min_track_counts_at_half(void)
{
    load(3 * MIN);
    run(89 * S, true);
    TEST_ASSERT_EQUAL(0, recorded);
    run(1 * S, true);
    TEST_ASSERT_EQUAL(1, recorded);
    TEST_ASSERT_EQUAL_UINT32(180, out.duration_s);
    TEST_ASSERT_EQUAL_UINT32(90, out.played_s);
    TEST_ASSERT_EQUAL_INT64(NOW + 100, out.start); // when it began
    run(90 * S, true);
    TEST_ASSERT_EQUAL(1, recorded); // once per run
}

static void test_a_10_min_track_counts_at_4_min(void)
{
    load(10 * MIN);
    run(4 * MIN - S, true);
    TEST_ASSERT_EQUAL(0, recorded);
    run(S, true);
    TEST_ASSERT_EQUAL(1, recorded);
}

static void test_paused_time_does_not_count(void)
{
    load(3 * MIN);
    run(60 * S, true);
    run(10 * MIN, false);
    TEST_ASSERT_EQUAL(0, recorded);
    run(29 * S, true);
    TEST_ASSERT_EQUAL(0, recorded);
    run(S, true);
    TEST_ASSERT_EQUAL(1, recorded);
}

// Seeking changes the position, not the time it was heard: nothing but time is
// counted, so a seek to the end and 10 s of playing is 10 s.
static void test_skipped_track_is_not_recorded(void)
{
    load(3 * MIN);
    run(10 * S, true); // seek forward, heard to the end
    load(3 * MIN);
    run(89 * S, true); // skipped just before half
    load(3 * MIN);
    TEST_ASSERT_EQUAL(0, recorded);
}

static void test_a_replay_counts_again(void)
{
    load(60 * S);
    run(60 * S, true);
    load(60 * S); // the same track again
    run(60 * S, true);
    TEST_ASSERT_EQUAL(2, recorded);
}

static void test_a_long_gap_between_steps_counts_little(void)
{
    load(3 * MIN);
    step(true);
    clock_ms += 10 * MIN; // asleep or stalled
    step(true);
    TEST_ASSERT_EQUAL(0, recorded);
    TEST_ASSERT_EQUAL_UINT32(2 * S, track.play.played_ms);
}

static void test_start_is_when_first_heard(void)
{
    load(60 * S);
    run(10 * MIN, false); // comes up paused
    const int64_t began = NOW + clock_ms / S;
    run(30 * S, true);
    TEST_ASSERT_EQUAL(1, recorded);
    TEST_ASSERT_EQUAL_INT64(began, out.start);
}

static void test_no_clock_gives_no_start_until_it_is_set(void)
{
    aka_scrobble_entry_t meta = {.artist = "A", .title = "T"};
    aka_scrobble_now_t at = {.now_ms = 100 * S};
    aka_scrobble_track_new(&track, &meta, 60 * S, &at);
    for (int i = 0; i <= 60; i++) {
        at.now_ms = 100 * S + i * 500;
        recorded += aka_scrobble_track_step(&track, true, &at, &out) ? 1 : 0;
    }
    TEST_ASSERT_EQUAL(1, recorded);
    TEST_ASSERT_EQUAL_INT64(0, out.start);
    TEST_ASSERT_EQUAL_UINT32(100, out.up_s);
}

static void test_unknown_length_counts_at_4_min_and_no_tags_no_record(void)
{
    load(0);
    run(4 * MIN, true);
    TEST_ASSERT_EQUAL(1, recorded);
    const aka_scrobble_now_t at = now();
    aka_scrobble_track_new(&track, NULL, 0, &at);
    run(5 * MIN, true);
    TEST_ASSERT_EQUAL(1, recorded);
}

static void test_fast_mode_takes_5_s(void)
{
    fast = true;
    load(120 * S);
    run(4 * S, true);
    TEST_ASSERT_EQUAL(0, recorded);
    run(S, true);
    TEST_ASSERT_EQUAL(1, recorded);
}

static void test_missing_tags_come_from_the_file_name(void)
{
    aka_scrobble_entry_t entry = {0};
    aka_scrobble_describe(&entry, "/sdcard/Music/test.flac", 0);
    TEST_ASSERT_EQUAL_STRING("test", entry.title);
    TEST_ASSERT_EQUAL_STRING("Unknown Artist", entry.artist);

    aka_scrobble_entry_t disc = {.artist = "Band", .title = "Whole Disc"};
    aka_scrobble_describe(&disc, "/sdcard/disc.flac", 3);
    TEST_ASSERT_EQUAL_STRING("disc #3", disc.title);
    TEST_ASSERT_EQUAL_STRING("Band", disc.artist);

    // Cut between characters.
    char path[300] = "/sdcard/";
    for (int i = 0; i < 100; i++) {
        strcat(path, "é");
    }
    aka_scrobble_entry_t wide = {0};
    aka_scrobble_describe(&wide, path, 0);
    TEST_ASSERT_EQUAL(126, strlen(wide.title));
}

// ---------------- when to submit ----------------

static aka_scrobble_facts_t facts(void)
{
    return (aka_scrobble_facts_t){.now_ms = S,
                                  .local_mode = true,
                                  .queued = true,
                                  .may_wake = true,
                                  .configured = 1,
                                  .ready = 1};
}

static void test_wifi_up_submits_on_a_trigger(void)
{
    int64_t periodic = AKA_SCROBBLE_PERIOD_MS;
    aka_scrobble_facts_t f = facts();
    f.wifi_up = true;
    TEST_ASSERT_EQUAL(0, aka_scrobble_plan(&f, &periodic).services);
    f.triggered = true;
    const aka_scrobble_plan_t plan = aka_scrobble_plan(&f, &periodic);
    TEST_ASSERT_EQUAL(1, plan.services);
    TEST_ASSERT_FALSE(plan.acquire);
}

static void test_every_30_minutes_in_local_mode_wifi_is_asked_for(void)
{
    int64_t periodic = AKA_SCROBBLE_PERIOD_MS;
    aka_scrobble_facts_t f = facts();
    f.triggered = true; // not enough to switch the radio on
    TEST_ASSERT_EQUAL(0, aka_scrobble_plan(&f, &periodic).services);
    f.now_ms = AKA_SCROBBLE_PERIOD_MS;
    const aka_scrobble_plan_t plan = aka_scrobble_plan(&f, &periodic);
    TEST_ASSERT_TRUE(plan.acquire);
    TEST_ASSERT_EQUAL_INT64(2 * AKA_SCROBBLE_PERIOD_MS, periodic);
}

static void test_wifi_is_not_switched_on_when_it_may_not(void)
{
    int64_t periodic = 0;
    aka_scrobble_facts_t f = facts();
    f.may_wake = false; // auto-off set, and the last tries were to no end
    f.retry_due = true;
    TEST_ASSERT_EQUAL(0, aka_scrobble_plan(&f, &periodic).services);
    f.wifi_up = true; // on for something else: send
    periodic = 0;
    TEST_ASSERT_EQUAL(1, aka_scrobble_plan(&f, &periodic).services);
}

static void test_nothing_without_a_queue_a_service_or_local_mode(void)
{
    int64_t periodic = 0;
    aka_scrobble_facts_t f = facts();
    f.queued = false;
    TEST_ASSERT_EQUAL(0, aka_scrobble_plan(&f, &periodic).services);
    f = facts();
    f.configured = f.ready = 0;
    periodic = 0;
    TEST_ASSERT_EQUAL(0, aka_scrobble_plan(&f, &periodic).services);
    f = facts();
    f.local_mode = false;
    periodic = 0;
    TEST_ASSERT_EQUAL(0, aka_scrobble_plan(&f, &periodic).services);
}

static void test_flush_ignores_the_back_off(void)
{
    int64_t periodic = AKA_SCROBBLE_PERIOD_MS;
    aka_scrobble_facts_t f = facts();
    f.ready = 0;
    f.forced = true;
    const aka_scrobble_plan_t plan = aka_scrobble_plan(&f, &periodic);
    TEST_ASSERT_EQUAL(1, plan.services);
    TEST_ASSERT_TRUE(plan.acquire);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_20_s_track_never_counts);
    RUN_TEST(test_a_track_of_exactly_30_s_never_counts);
    RUN_TEST(test_a_3_min_track_counts_at_half);
    RUN_TEST(test_a_10_min_track_counts_at_4_min);
    RUN_TEST(test_paused_time_does_not_count);
    RUN_TEST(test_skipped_track_is_not_recorded);
    RUN_TEST(test_a_replay_counts_again);
    RUN_TEST(test_a_long_gap_between_steps_counts_little);
    RUN_TEST(test_start_is_when_first_heard);
    RUN_TEST(test_no_clock_gives_no_start_until_it_is_set);
    RUN_TEST(test_unknown_length_counts_at_4_min_and_no_tags_no_record);
    RUN_TEST(test_fast_mode_takes_5_s);
    RUN_TEST(test_missing_tags_come_from_the_file_name);
    RUN_TEST(test_wifi_up_submits_on_a_trigger);
    RUN_TEST(test_every_30_minutes_in_local_mode_wifi_is_asked_for);
    RUN_TEST(test_wifi_is_not_switched_on_when_it_may_not);
    RUN_TEST(test_nothing_without_a_queue_a_service_or_local_mode);
    RUN_TEST(test_flush_ignores_the_back_off);
    return UNITY_END();
}
