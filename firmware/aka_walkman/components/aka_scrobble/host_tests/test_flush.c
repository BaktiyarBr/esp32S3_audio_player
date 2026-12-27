// Submitting the queue against a fake server: batches, the back-off (E-5), what
// a rejection drops, two services, and times set after the fact (E-7).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_scrobble_flush.h"
#include "aka_scrobble_port.h"
#include "host_log.h"
#include "unity.h"

#define PATH "card/scrobble.queue"
#define MIN_MS 60000
#define NOW 1700000000

static aka_scrobble_queue_t queue;
static char work[AKA_SCROBBLE_WORK_BYTES];
static aka_scrobble_state_t state;
static aka_scrobble_config_t config;
static aka_scrobble_clock_t clock_now;

// The server: an answer per request, then 200 for good.
static int statuses[8];
static const char *answers[8];
static unsigned scripted;
static unsigned requests;
static unsigned listens[64]; // entries per request
static const char *reject_title; // a batch holding it gets 400
static const char *fail_url;     // requests to it get 503
static bool no_memory;
static char last_body[AKA_SCROBBLE_BODY_BYTES];
static bool locked;

void aka_scrobble_port_lock(void)
{
    TEST_ASSERT_FALSE(locked);
    locked = true;
}

void aka_scrobble_port_unlock(void)
{
    TEST_ASSERT_TRUE(locked);
    locked = false;
}

void *aka_scrobble_port_alloc(size_t bytes)
{
    return calloc(1, bytes);
}

void aka_scrobble_port_free(void *memory)
{
    free(memory);
}

static unsigned count_of(const char *text, const char *what)
{
    unsigned count = 0;
    for (const char *at = strstr(text, what); at != NULL; at = strstr(at + 1, what)) {
        count++;
    }
    return count;
}

esp_err_t aka_scrobble_port_post(const aka_scrobble_request_t *request, int *status,
                                 char *answer, size_t size)
{
    TEST_ASSERT_FALSE(locked); // never across a request
    if (no_memory) {
        return ESP_ERR_NO_MEM;
    }
    snprintf(last_body, sizeof(last_body), "%s", request->body);
    const bool lb = strstr(request->url, "submit-listens") != NULL;
    if (requests < 64) {
        listens[requests] = count_of(request->body, lb ? "\"track_name\"" : "&track%5B");
    }
    *status = requests < scripted ? statuses[requests] : 200;
    snprintf(answer, size, "%s",
             requests < scripted && answers[requests] != NULL ? answers[requests] : "{}");
    if (fail_url != NULL && strstr(request->url, fail_url) != NULL) {
        *status = 503;
    }
    if (reject_title != NULL && strstr(request->body, reject_title) != NULL) {
        *status = 400;
    }
    requests++;
    return ESP_OK;
}

void setUp(void)
{
    mkdir("card", 0775);
    remove(PATH);
    remove(PATH ".new");
    aka_scrobble_queue_init(&queue, PATH, work);
    state = (aka_scrobble_state_t){0};
    config = (aka_scrobble_config_t){.lb_token = "secret-token-123"};
    clock_now = (aka_scrobble_clock_t){.now_ms = 1000, .unix_now = NOW, .up_s = 1, .boot = 5};
    scripted = requests = 0;
    memset(answers, 0, sizeof(answers));
    reject_title = NULL;
    fail_url = NULL;
    no_memory = false;
    locked = false;
    aka_host_log_reset();
}

void tearDown(void) {}

static void append_at(const char *title, int64_t start, uint32_t boot, uint32_t up_s)
{
    aka_scrobble_entry_t made = {
        .artist = "A", .start = start, .boot = boot, .up_s = up_s, .played_s = 90};
    snprintf(made.title, sizeof(made.title), "%s", title);
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_append(&queue, &made));
}

static void append(int count)
{
    for (int i = 0; i < count; i++) {
        char title[16];
        snprintf(title, sizeof(title), "t%03d", i);
        append_at(title, NOW - 1000 + i, 5, 0);
    }
}

static aka_scrobble_outcome_t flush(void)
{
    return aka_scrobble_flush(&queue, &config, &state,
                              AKA_SCROBBLE_LB | AKA_SCROBBLE_LASTFM, &clock_now);
}

static void both(void)
{
    strcpy(config.lastfm_session, "SK");
    strcpy(config.lastfm_key, "KEY");
    strcpy(config.lastfm_secret, "SECRET");
}

static void test_one_entry_is_sent_and_removed_and_no_token_is_logged(void)
{
    append(1);
    TEST_ASSERT_FALSE(flush().failed);
    TEST_ASSERT_EQUAL(1, requests);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
    TEST_ASSERT_NOT_NULL(
        strstr(aka_host_log_text(), "scrobble: submit n=1 service=lb ok=1"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "secret-token"));
}

static void test_batches_of_at_most_50(void)
{
    append(120);
    const aka_scrobble_outcome_t outcome = flush();
    TEST_ASSERT_FALSE(outcome.more);
    TEST_ASSERT_EQUAL(3, requests);
    TEST_ASSERT_EQUAL(50, listens[0]);
    TEST_ASSERT_EQUAL(50, listens[1]);
    TEST_ASSERT_EQUAL(20, listens[2]);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
}

static void test_a_long_queue_takes_several_passes(void)
{
    append(AKA_SCROBBLE_PASS_BATCHES * AKA_SCROBBLE_BATCH_MAX + 1);
    TEST_ASSERT_TRUE(flush().more);
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
    TEST_ASSERT_FALSE(flush().more);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
}

// 500 three times, then 200: tried again after 1, 5 and 30 minutes.
static void test_back_off_of_1_5_and_30_minutes(void)
{
    static const int WAITS_MIN[] = {1, 5, 30};
    append(2);
    statuses[0] = statuses[1] = statuses[2] = 500;
    scripted = 3;
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_TRUE(flush().failed);
        TEST_ASSERT_EQUAL(i + 1, requests);
        TEST_ASSERT_EQUAL_UINT32(2, queue.count);
        const int64_t at = clock_now.now_ms + WAITS_MIN[i] * MIN_MS;
        TEST_ASSERT_EQUAL(0, aka_scrobble_ready(&state, AKA_SCROBBLE_LB, at - 1));
        TEST_ASSERT_FALSE(aka_scrobble_retry_due(&state, AKA_SCROBBLE_LB, at - 1));
        TEST_ASSERT_TRUE(aka_scrobble_retry_due(&state, AKA_SCROBBLE_LB, at));
        TEST_ASSERT_EQUAL(AKA_SCROBBLE_LB,
                          aka_scrobble_ready(&state, AKA_SCROBBLE_LB, at));
        clock_now.now_ms = at;
    }
    TEST_ASSERT_FALSE(flush().failed);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
    TEST_ASSERT_FALSE(aka_scrobble_retry_due(&state, AKA_SCROBBLE_LB, INT64_MAX));
}

static void test_the_back_off_stays_at_30_minutes(void)
{
    for (int i = 0; i < 5; i++) {
        aka_scrobble_fail(&state, AKA_SCROBBLE_LB, 0);
    }
    TEST_ASSERT_EQUAL(0, aka_scrobble_ready(&state, AKA_SCROBBLE_LB, 30 * MIN_MS - 1));
    TEST_ASSERT_EQUAL(1, aka_scrobble_ready(&state, AKA_SCROBBLE_LB, 30 * MIN_MS));
}

// Failed, then the entry at fault is dropped: nothing is left for that service,
// so it must not stay due and switch Wi-Fi on over and over.
static void test_a_failure_is_forgotten_once_nothing_is_left(void)
{
    both();
    append(1);
    statuses[0] = 503; // ListenBrainz fails
    statuses[1] = 503; // and Last.fm
    scripted = 2;
    flush();
    requests = scripted = 0;
    statuses[0] = 400; // Last.fm alone rejects it now
    scripted = 1;
    clock_now.now_ms += MIN_MS;
    aka_scrobble_fail(&state, AKA_SCROBBLE_LB, clock_now.now_ms); // still waiting
    aka_scrobble_flush(&queue, &config, &state, AKA_SCROBBLE_LASTFM, &clock_now);
    TEST_ASSERT_FALSE(aka_scrobble_retry_due(&state, AKA_SCROBBLE_LASTFM, INT64_MAX));
    TEST_ASSERT_EQUAL_UINT32(1, queue.count); // ListenBrainz's still
}

// A stamp that drops a damaged line renumbers the queue: the marks of a pass
// that is under way must not be used on it.
static void test_dropping_a_damaged_line_changes_the_generation(void)
{
    FILE *file = fopen(PATH, "wb");
    fputs("damaged\n", file);
    fclose(file);
    append_at("x", 0, 5, 0);
    const uint32_t before = queue.generation;
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_stamp_queue(&queue, &clock_now));
    TEST_ASSERT_NOT_EQUAL(before, queue.generation);
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
}

static void test_a_bad_token_keeps_the_entries(void)
{
    append(1);
    statuses[0] = 401;
    scripted = 1;
    TEST_ASSERT_TRUE(flush().failed);
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "auth failed service=lb"));
}

static void test_low_memory_keeps_the_queue(void)
{
    append(1);
    no_memory = true;
    TEST_ASSERT_TRUE(flush().failed);
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "low memory"));
}

static void test_only_the_entry_at_fault_is_rejected(void)
{
    append(4);
    reject_title = "t002";
    TEST_ASSERT_FALSE(flush().failed);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
    TEST_ASSERT_EQUAL(5, requests); // the batch, then one by one
    TEST_ASSERT_EQUAL(1, count_of(aka_host_log_text(), "scrobble: rejected"));
    TEST_ASSERT_EQUAL(3, count_of(aka_host_log_text(), "submit n=1 service=lb ok=1"));
}

static void test_one_failing_service_does_not_stop_the_other(void)
{
    both();
    const int pass = AKA_SCROBBLE_PASS_BATCHES * AKA_SCROBBLE_BATCH_MAX;
    append(pass + 1);
    // ListenBrainz takes its ten batches; Last.fm fails.
    fail_url = "/2.0/";
    const aka_scrobble_outcome_t first = flush();
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_LASTFM, first.failed);
    TEST_ASSERT_EQUAL(AKA_SCROBBLE_LB, first.more);
    const aka_scrobble_outcome_t second =
        aka_scrobble_flush(&queue, &config, &state, first.more & ~first.failed, &clock_now);
    TEST_ASSERT_EQUAL(0, second.more);
    TEST_ASSERT_EQUAL(0, second.failed);
    TEST_ASSERT_EQUAL(1, listens[requests - 1]); // the 501st went too
}

static void test_an_entry_stays_until_both_services_have_it(void)
{
    both();
    append(1);
    statuses[0] = 200; // ListenBrainz takes it
    statuses[1] = 503; // Last.fm does not
    scripted = 2;
    TEST_ASSERT_TRUE(flush().failed);
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
    requests = scripted = 0;
    aka_scrobble_forgive(&state, AKA_SCROBBLE_LASTFM);
    TEST_ASSERT_FALSE(flush().failed);
    TEST_ASSERT_EQUAL(1, requests); // only Last.fm again
    TEST_ASSERT_NOT_NULL(strstr(last_body, "method=track.scrobble"));
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
}

static void test_removing_a_token_lets_go_of_what_the_other_has(void)
{
    both();
    append(1);
    statuses[1] = 503; // ListenBrainz takes it, Last.fm does not
    statuses[0] = 200;
    scripted = 2;
    flush();
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
    config.lastfm_session[0] = '\0';
    requests = scripted = 0;
    TEST_ASSERT_FALSE(flush().failed);
    TEST_ASSERT_EQUAL(0, requests);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
}

static void test_a_file_of_damaged_lines_is_emptied(void)
{
    FILE *file = fopen(PATH, "wb");
    fputs("not an entry\n{\"artist\":\"cu", file);
    fclose(file);
    TEST_ASSERT_FALSE(flush().failed);
    TEST_ASSERT_EQUAL(0, requests);
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
}

// ---------------- E-7: no clock ----------------

static bool first(void *ctx, uint32_t number, const aka_scrobble_entry_t *found)
{
    (void)number;
    *(aka_scrobble_entry_t *)ctx = *found;
    return false;
}

static aka_scrobble_entry_t head(void)
{
    aka_scrobble_entry_t found = {0};
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_read(&queue, 0, first, &found));
    return found;
}

static void test_without_a_clock_nothing_is_sent(void)
{
    append_at("x", 0, 5, 10);
    clock_now.unix_now = 0;
    flush();
    TEST_ASSERT_EQUAL(0, requests);
    TEST_ASSERT_EQUAL_UINT32(1, queue.count);
}

static void test_the_time_is_stamped_once_the_clock_is_set(void)
{
    append_at("x", 0, 5, 10);
    clock_now.up_s = 310; // NTP came 300 s after the track began
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_stamp_queue(&queue, &clock_now));
    const aka_scrobble_entry_t found = head();
    TEST_ASSERT_EQUAL_INT64(NOW - 300, found.start);
    TEST_ASSERT_FALSE(found.time_unknown);
}

static void test_an_entry_of_an_earlier_start_is_marked_unknown(void)
{
    append_at("x", 0, 4, 1000);
    statuses[0] = 500;
    scripted = 1;
    flush();
    const aka_scrobble_entry_t found = head();
    TEST_ASSERT_TRUE(found.time_unknown);
    TEST_ASSERT_EQUAL_INT64(NOW - 90, found.start); // the sync less what was played
}

static void test_now_playing_is_not_queued(void)
{
    const aka_scrobble_entry_t now = {.artist = "A", .title = "T"};
    aka_scrobble_now_playing(&config, &now);
    TEST_ASSERT_EQUAL(1, requests);
    TEST_ASSERT_NOT_NULL(strstr(last_body, "playing_now"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_scrobble_queue_load(&queue));
    TEST_ASSERT_EQUAL_UINT32(0, queue.count);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_one_entry_is_sent_and_removed_and_no_token_is_logged);
    RUN_TEST(test_batches_of_at_most_50);
    RUN_TEST(test_a_long_queue_takes_several_passes);
    RUN_TEST(test_back_off_of_1_5_and_30_minutes);
    RUN_TEST(test_the_back_off_stays_at_30_minutes);
    RUN_TEST(test_a_failure_is_forgotten_once_nothing_is_left);
    RUN_TEST(test_dropping_a_damaged_line_changes_the_generation);
    RUN_TEST(test_a_bad_token_keeps_the_entries);
    RUN_TEST(test_low_memory_keeps_the_queue);
    RUN_TEST(test_only_the_entry_at_fault_is_rejected);
    RUN_TEST(test_one_failing_service_does_not_stop_the_other);
    RUN_TEST(test_an_entry_stays_until_both_services_have_it);
    RUN_TEST(test_removing_a_token_lets_go_of_what_the_other_has);
    RUN_TEST(test_a_file_of_damaged_lines_is_emptied);
    RUN_TEST(test_without_a_clock_nothing_is_sent);
    RUN_TEST(test_the_time_is_stamped_once_the_clock_is_set);
    RUN_TEST(test_an_entry_of_an_earlier_start_is_marked_unknown);
    RUN_TEST(test_now_playing_is_not_queued);
    return UNITY_END();
}
