// From a job of the renderer to the player (ticket 040, FR-2, FR-3, FR-5 and
// the edge cases). The player, the stream of ticket 041 and the server behind
// the ranged source are fakes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_dlna_play.h"
#include "aka_dlna_source.h"
#include "aka_player.h"
#include "host_log.h"
#include "unity.h"

#define FILE_BYTES 200000
#define SKIPPABLE 4096 // that many bytes are there already

static struct {
    // The server behind the ranged source.
    bool refuses;
    int status;
    bool ranges;
    char type[64];
    int gets;
    uint64_t from;
    int64_t total;
    bool stalls;
    bool endless_header; // the player reads until the source gives up
    uint32_t read_ms; // that each read takes
    uint32_t alive_at;
    uint32_t longest_quiet;
    // The stream of ticket 041.
    esp_err_t open_err;
    esp_err_t wait_err;
    aka_stream_error_t error;
    int http_status;
    aka_stream_state_t state;
    const char *hint;
    int streams;
    aka_stream_closed_fn closed;
    void *closed_ctx;
    // The player.
    aka_src_t *src;
    char played_hint[64];
    aka_session_info_t info;
    esp_err_t play_err;
    int stops;
    int pauses;
    int seeks;
    uint32_t seek_ms;
    // What the renderer was told.
    int opened_code;
    int opens;
    int sought_code;
    int closes;
    bool overtaken;
    unsigned let_go_serial;
    bool let_go_ran_out;
    bool let_go_waits;
    char toast[64];
    uint32_t now;
    int allocations;
} fake;

static aka_dlna_play_t play;

// ---------------- the server behind the ranged source ----------------

struct aka_dlna_get {
    uint64_t at;
};

uint32_t aka_dlna_get_now_ms(void)
{
    return fake.now;
}

// The longest the reader went without a sign of life.
static void sign_of_life(void)
{
    const uint32_t quiet = fake.now - fake.alive_at;
    fake.longest_quiet = quiet > fake.longest_quiet ? quiet : fake.longest_quiet;
    fake.alive_at = fake.now;
}

void aka_dlna_get_alive(void)
{
    sign_of_life();
}

aka_dlna_get_t *aka_dlna_get_open(const char *url, uint64_t from, uint32_t wait_ms,
                                  aka_dlna_answer_t *answer)
{
    (void)url;
    (void)wait_ms;
    fake.gets++;
    fake.from = from;
    *answer =
        (aka_dlna_answer_t){.status = fake.status, .total = fake.total, .ranges = fake.ranges};
    snprintf(answer->type, sizeof(answer->type), "%s", fake.type);
    if (fake.refuses || (from > 0 && !fake.ranges)) {
        return NULL;
    }
    aka_dlna_get_t *get = aka_dlna_get_alloc(sizeof(*get));
    get->at = from;
    return get;
}

int aka_dlna_get_read(aka_dlna_get_t *get, void *buffer, size_t len, uint32_t wait_ms)
{
    if (fake.stalls || fake.read_ms > wait_ms) {
        fake.now += wait_ms < 3500 ? wait_ms : 3500;
        return AKA_DLNA_GET_STALLED;
    }
    fake.now += fake.read_ms;
    size_t n = len < 1000 ? len : 1000;
    n = get->at + n > (uint64_t)fake.total ? (size_t)((uint64_t)fake.total - get->at) : n;
    for (size_t i = 0; i < n; i++) {
        ((uint8_t *)buffer)[i] = (uint8_t)(get->at + i);
    }
    get->at += n;
    return (int)n;
}

bool aka_dlna_get_skip(aka_dlna_get_t *get, size_t len)
{
    if (len > SKIPPABLE) {
        return false;
    }
    get->at += len;
    return true;
}

void aka_dlna_get_close(aka_dlna_get_t *get)
{
    aka_dlna_get_release(get);
}

void *aka_dlna_get_alloc(size_t bytes)
{
    fake.allocations++;
    return malloc(bytes);
}

void aka_dlna_get_release(void *memory)
{
    fake.allocations -= memory != NULL ? 1 : 0;
    free(memory);
}

// ---------------- the stream of ticket 041 ----------------

struct aka_stream {
    int unused;
};
static struct aka_stream the_stream;

typedef struct {
    aka_src_t base;
    aka_stream_closed_fn closed;
    void *ctx;
} stream_src_t;

static int nothing_read(aka_src_t *src, void *buffer, size_t len)
{
    (void)src;
    (void)buffer;
    (void)len;
    return 0;
}

static void stream_src_close(aka_src_t *src)
{
    stream_src_t *s = (stream_src_t *)src;
    s->closed(s->ctx, false);
    free(s);
}

esp_err_t aka_stream_open(const char *url, aka_stream_t **out)
{
    (void)url;
    if (fake.open_err != ESP_OK) {
        return fake.open_err;
    }
    fake.streams++;
    *out = &the_stream;
    return ESP_OK;
}

esp_err_t aka_stream_wait(aka_stream_t *stream, uint32_t timeout_ms)
{
    (void)stream;
    fake.now += timeout_ms;
    return fake.wait_err;
}

void aka_stream_info(aka_stream_t *stream, aka_stream_info_t *out)
{
    (void)stream;
    *out = (aka_stream_info_t){.state = fake.state,
                               .error = fake.error,
                               .http_status = fake.http_status,
                               .hint = fake.hint};
}

esp_err_t aka_stream_source(aka_stream_t *stream, aka_stream_closed_fn closed, void *ctx,
                            aka_src_t **out)
{
    (void)stream;
    stream_src_t *s = calloc(1, sizeof(*s));
    s->base = (aka_src_t){.read = nothing_read, .close = stream_src_close};
    s->closed = closed;
    s->ctx = ctx;
    fake.closed = closed;
    fake.closed_ctx = ctx;
    *out = &s->base;
    return ESP_OK;
}

void aka_stream_close(aka_stream_t *stream)
{
    fake.streams -= stream != NULL ? 1 : 0;
}

const char *aka_stream_error_text(aka_stream_error_t error)
{
    (void)error;
    return "refused";
}

// ---------------- the player ----------------

static void player_lets_go(void)
{
    aka_src_t *src = fake.src;
    fake.src = NULL;
    if (src != NULL) {
        src->close(src);
    }
}

esp_err_t aka_player_play_src(aka_src_t *src, const char *hint, const aka_session_info_t *info)
{
    player_lets_go();
    if (fake.play_err != ESP_OK) {
        src->close(src);
        return fake.play_err;
    }
    if (fake.endless_header) {
        static uint8_t skipped[4096];
        int got = 0;
        while ((got = src->read(src, skipped, sizeof(skipped))) > 0) {
        }
        src->close(src);
        return got < 0 ? ESP_FAIL : ESP_OK;
    }
    fake.src = src;
    snprintf(fake.played_hint, sizeof(fake.played_hint), "%s", hint);
    fake.info = *info;
    fake.info.state = AKA_SESSION_PLAYING;
    return ESP_OK;
}

esp_err_t aka_player_stop(void)
{
    fake.stops++;
    player_lets_go();
    return ESP_OK;
}

esp_err_t aka_player_pause(void)
{
    fake.pauses++;
    fake.info.state = AKA_SESSION_PAUSED;
    return ESP_OK;
}

esp_err_t aka_player_resume(void)
{
    fake.info.state = AKA_SESSION_PLAYING;
    return ESP_OK;
}

esp_err_t aka_player_seek(uint32_t position_ms)
{
    fake.seeks++;
    fake.seek_ms = position_ms;
    return ESP_OK;
}

esp_err_t aka_session_info(aka_session_info_t *out)
{
    *out = fake.info;
    return ESP_OK;
}

esp_err_t aka_session_activate(aka_session_t *session)
{
    (void)session;
    return ESP_OK;
}

// ---------------- the renderer's side ----------------

static void opened(void *ctx, unsigned play_id, int code, uint32_t duration_ms)
{
    (void)ctx;
    (void)play_id;
    (void)duration_ms;
    fake.opened_code = code;
    fake.opens++;
}

static void sought(void *ctx, unsigned play_id, int code)
{
    (void)ctx;
    (void)play_id;
    fake.sought_code = code;
}

static void closed(void *ctx, unsigned play_id)
{
    (void)ctx;
    (void)play_id;
    fake.closes++;
}

static bool overtaken(void *ctx, unsigned play_id)
{
    (void)ctx;
    (void)play_id;
    return fake.overtaken;
}

static void toast(void *ctx, const char *text)
{
    (void)ctx;
    snprintf(fake.toast, sizeof(fake.toast), "%s", text);
}

static void let_go(void *ctx, unsigned serial, bool ran_out)
{
    (void)ctx;
    fake.let_go_serial = serial;
    fake.let_go_ran_out = ran_out;
    fake.let_go_waits = true;
}

static uint32_t now_ms(void)
{
    return fake.now;
}

// What the play task does between jobs.
static void take_notices(void)
{
    if (fake.let_go_waits) {
        fake.let_go_waits = false;
        aka_dlna_play_let_go(&play, fake.let_go_serial, fake.let_go_ran_out);
    }
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.status = 200;
    fake.ranges = true;
    fake.total = FILE_BYTES;
    fake.hint = "flac";
    fake.state = AKA_STREAM_READY;
    fake.opened_code = -1;
    fake.sought_code = -1;
    const aka_dlna_play_ports_t ports = {.opened = opened,
                                         .sought = sought,
                                         .closed = closed,
                                         .overtaken = overtaken,
                                         .toast = toast,
                                         .let_go = let_go,
                                         .now_ms = now_ms};
    aka_dlna_play_init(&play, &ports);
    aka_host_log_reset();
}

void tearDown(void)
{
    aka_dlna_play_end(&play);
    player_lets_go();
    TEST_ASSERT_EQUAL(0, fake.streams);
    TEST_ASSERT_EQUAL(0, fake.allocations);
}

static void job(aka_dlna_do_t act, unsigned play_id, const char *uri, const char *mime)
{
    static aka_dlna_job_t wanted;
    wanted = (aka_dlna_job_t){.act = act, .play_id = play_id, .seek_ms = 5000};
    snprintf(wanted.uri, sizeof(wanted.uri), "%s", uri);
    snprintf(wanted.mime, sizeof(wanted.mime), "%s", mime);
    aka_dlna_play_job(&play, &wanted);
    take_notices();
}

static void open(const char *uri, const char *mime)
{
    job(AKA_DLNA_DO_OPEN, 1, uri, mime);
}

#define URL "http://192.168.1.9:8000/music/song.flac?k=1"

static bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

// Ticket 040, FR-3.
static void test_play_goes_through_the_stream_and_logs(void)
{
    open(URL, "audio/flac");
    TEST_ASSERT_EQUAL(0, fake.opened_code);
    TEST_ASSERT_EQUAL_STRING("flac", fake.played_hint);
    TEST_ASSERT_EQUAL_STRING("DLNA", fake.info.source);
    TEST_ASSERT_EQUAL_STRING("song.flac", fake.info.title);
    TEST_ASSERT_TRUE_MESSAGE(logged("dlna: play url=***/music/song.flac codec=flac"),
                             aka_host_log_text());
    TEST_ASSERT_FALSE(logged("192.168"));
    TEST_ASSERT_EQUAL(0, fake.gets);
}

static void test_an_unreachable_address_and_a_bad_status(void)
{
    fake.wait_err = ESP_FAIL;
    fake.error = AKA_STREAM_ERR_CONNECT;
    open(URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_NOT_FOUND, fake.opened_code);
    TEST_ASSERT_TRUE(logged("dlna: fetch failed -1"));
    fake.error = AKA_STREAM_ERR_HTTP;
    fake.http_status = 404;
    open(URL, "");
    TEST_ASSERT_TRUE(logged("dlna: fetch failed 404"));
    TEST_ASSERT_EQUAL(0, fake.streams);
}

static void test_a_silent_server_is_given_up(void)
{
    fake.wait_err = ESP_ERR_TIMEOUT;
    open(URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_NOT_FOUND, fake.opened_code);
    TEST_ASSERT_TRUE(fake.now >= AKA_DLNA_OPEN_MS);
    TEST_ASSERT_TRUE(logged("timeout"));
}

static void test_a_newer_job_ends_the_wait_without_a_word(void)
{
    fake.wait_err = ESP_ERR_TIMEOUT;
    fake.overtaken = true;
    open(URL, "");
    TEST_ASSERT_EQUAL(0, fake.opens);
    TEST_ASSERT_EQUAL(0, fake.streams);
}

static void test_unsupported_and_no_memory(void)
{
    fake.play_err = ESP_ERR_NOT_SUPPORTED;
    open(URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_MIME, fake.opened_code);
    TEST_ASSERT_TRUE(logged("dlna: unsupported"));
    TEST_ASSERT_EQUAL_STRING("Unsupported format", fake.toast);
    fake.play_err = ESP_OK;
    fake.open_err = ESP_ERR_NO_MEM;
    open(URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_FAILED, fake.opened_code);
    TEST_ASSERT_EQUAL_STRING("Not enough memory", fake.toast);
}

static void test_wav_goes_the_ranged_way(void)
{
    open("http://192.168.1.9/a.wav", "");
    TEST_ASSERT_EQUAL(0, fake.opened_code);
    TEST_ASSERT_EQUAL_STRING("wav", fake.played_hint);
    TEST_ASSERT_EQUAL(1, fake.gets);
    TEST_ASSERT_TRUE(fake.src->seekable);
}

static void test_the_stream_saying_unsupported_tries_the_other_way(void)
{
    fake.wait_err = ESP_ERR_NOT_SUPPORTED;
    snprintf(fake.type, sizeof(fake.type), "audio/mp4");
    open("http://192.168.1.9/track", "");
    TEST_ASSERT_EQUAL(0, fake.opened_code);
    TEST_ASSERT_EQUAL_STRING("audio/mp4", fake.played_hint);
    TEST_ASSERT_EQUAL(0, fake.streams);
}

static void test_pause_resume_and_stop(void)
{
    open(URL, "");
    job(AKA_DLNA_DO_PAUSE, 1, "", "");
    TEST_ASSERT_EQUAL(1, fake.pauses);
    job(AKA_DLNA_DO_PAUSE, 2, "", ""); // of something else
    TEST_ASSERT_EQUAL(1, fake.pauses);
    job(AKA_DLNA_DO_RESUME, 1, "", "");
    job(AKA_DLNA_DO_STOP, 2, "", "");
    TEST_ASSERT_EQUAL(1, fake.stops);
    TEST_ASSERT_EQUAL(0, fake.closes); // it was asked for: nothing to tell
}

// Ticket 040, FR-2: Seek.
static void test_seek_changes_to_the_ranged_source(void)
{
    open(URL, "");
    job(AKA_DLNA_DO_PAUSE, 1, "", "");
    job(AKA_DLNA_DO_SEEK, 1, URL, "");
    TEST_ASSERT_EQUAL(0, fake.sought_code);
    TEST_ASSERT_EQUAL(5000, fake.seek_ms);
    TEST_ASSERT_EQUAL(2, fake.pauses); // it was paused, and stays so
    TEST_ASSERT_EQUAL(0, fake.streams);
    TEST_ASSERT_EQUAL(0, fake.closes);
    job(AKA_DLNA_DO_SEEK, 1, URL, "");
    TEST_ASSERT_EQUAL(1, fake.gets); // the second seek uses what is there
    TEST_ASSERT_EQUAL(2, fake.seeks);
}

// Python's http.server, as eval.md uses it, gives no parts.
static void test_seek_with_a_server_that_gives_no_parts(void)
{
    open(URL, "");
    fake.ranges = false;
    job(AKA_DLNA_DO_SEEK, 1, URL, "");
    TEST_ASSERT_EQUAL(0, fake.sought_code);
    TEST_ASSERT_TRUE(fake.src->seekable);
    TEST_ASSERT_EQUAL(FILE_BYTES, fake.src->size(fake.src));
    uint8_t byte = 0;
    TEST_ASSERT_EQUAL(ESP_OK, fake.src->seek(fake.src, 1000));
    TEST_ASSERT_EQUAL(1, fake.src->read(fake.src, &byte, 1));
    TEST_ASSERT_EQUAL((uint8_t)1000, byte);
    TEST_ASSERT_EQUAL(0, fake.closes);
}

static void test_a_file_too_large_to_copy_cannot_be_seeked(void)
{
    open(URL, "");
    fake.ranges = false;
    fake.total = (int64_t)AKA_DLNA_COPY_MAX + 1;
    job(AKA_DLNA_DO_SEEK, 1, URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_SEEK_MODE, fake.sought_code);
    TEST_ASSERT_EQUAL(0, fake.closes); // it plays on
    TEST_ASSERT_NOT_NULL(fake.src);
    player_lets_go(); // and its end is still heard of
    take_notices();
    TEST_ASSERT_EQUAL(1, fake.closes);
    job(AKA_DLNA_DO_SEEK, 9, URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_TRANSITION, fake.sought_code);
}

static void test_a_server_that_stalls_is_not_waited_for_twice(void)
{
    open("http://192.168.1.9/a.wav", "");
    fake.stalls = true;
    uint8_t buffer[16];
    TEST_ASSERT_EQUAL(-1, fake.src->read(fake.src, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL(1, fake.gets);
}

// Each read brings something, so none stalls; together they must still end
// before the watchdog does (10 s).
static void test_a_trickling_server_cannot_hold_the_player(void)
{
    open("http://192.168.1.9/a.wav", "");
    fake.read_ms = 3000;
    const uint32_t since = fake.now;
    static uint8_t buffer[32 * 1024];
    size_t got = 0;
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_src_read_full(fake.src, buffer, sizeof(buffer), &got));
    TEST_ASSERT_TRUE(fake.now - since <= 8000);
    TEST_ASSERT_EQUAL(-1, fake.src->read(fake.src, buffer, 16)); // and at once
    TEST_ASSERT_TRUE(fake.now - since <= 8000);
}

// A slow server that is fast enough to be kept, and much to read in one go.
// A header that never ends, fast enough to keep its credit.
static void test_an_endless_header_is_given_up(void)
{
    fake.endless_header = true;
    fake.total = INT64_MAX / 2;
    fake.read_ms = 25;
    const uint32_t since = fake.now;
    open("http://192.168.1.9/a.wav", "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_FAILED, fake.opened_code);
    TEST_ASSERT_UINT32_WITHIN(500, AKA_DLNA_CALL_MS, fake.now - since);
}

static void test_a_long_read_shows_signs_of_life(void)
{
    open("http://192.168.1.9/a.wav", "");
    fake.read_ms = 25; // 40 kB/s
    fake.alive_at = fake.now;
    static uint8_t buffer[FILE_BYTES];
    size_t got = 0;
    const uint32_t since = fake.now;
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_read_full(fake.src, buffer, sizeof(buffer), &got));
    sign_of_life();
    TEST_ASSERT_TRUE(fake.now - since > 4000);
    TEST_ASSERT_TRUE(fake.longest_quiet <= 100);
}

static void test_a_fast_enough_server_is_never_given_up(void)
{
    open("http://192.168.1.9/a.wav", "");
    fake.read_ms = 20; // 50 kB/s
    static uint8_t buffer[FILE_BYTES];
    size_t got = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_src_read_full(fake.src, buffer, sizeof(buffer), &got));
    TEST_ASSERT_EQUAL(FILE_BYTES, got);
}

static void test_a_seek_leaves_music_that_was_started_meanwhile(void)
{
    open(URL, "");
    snprintf(fake.info.source, sizeof(fake.info.source), "local");
    job(AKA_DLNA_DO_SEEK, 1, URL, "");
    TEST_ASSERT_EQUAL(AKA_DLNA_ERR_TRANSITION, fake.sought_code);
    TEST_ASSERT_EQUAL(0, fake.seeks);
    TEST_ASSERT_EQUAL(0, fake.gets);
}

static void test_a_stop_during_the_opening_keeps_the_player_quiet(void)
{
    fake.overtaken = true;
    open("http://192.168.1.9/a.wav", "");
    TEST_ASSERT_NULL(fake.src);
    TEST_ASSERT_EQUAL(0, fake.opens);
}

static void test_the_end_of_the_music_is_told_once(void)
{
    open(URL, "");
    player_lets_go(); // the end, or another sound took the player
    take_notices();
    TEST_ASSERT_EQUAL(1, fake.closes);
    TEST_ASSERT_EQUAL(0, fake.streams);
}

static void test_a_radio_that_ran_dry_goes_on(void)
{
    fake.hint = "mp3";
    open("http://192.168.1.9/radio", "audio/mpeg");
    aka_src_t *first = fake.src;
    fake.src = NULL;
    fake.info.state = AKA_SESSION_STOPPED;
    fake.closed(fake.closed_ctx, true); // it ran out while the stream lives
    free(first);
    take_notices();
    TEST_ASSERT_NOT_NULL(fake.src);
    TEST_ASSERT_EQUAL(0, fake.closes);
}

static void test_a_radio_that_ran_dry_leaves_other_music_alone(void)
{
    fake.hint = "mp3";
    open("http://192.168.1.9/radio", "audio/mpeg");
    aka_src_t *first = fake.src;
    fake.src = NULL;
    fake.info.state = AKA_SESSION_PLAYING; // something else was started
    fake.closed(fake.closed_ctx, true);
    free(first);
    take_notices();
    TEST_ASSERT_NULL(fake.src);
    TEST_ASSERT_EQUAL(1, fake.closes);
}

// ---------------- the sources ----------------

static void test_the_ranged_source_reads_and_seeks(void)
{
    aka_src_t *src = NULL;
    aka_dlna_answer_t answer;
    TEST_ASSERT_EQUAL(ESP_OK, aka_dlna_range_open("http://x/a", NULL, NULL, &src, &answer));
    uint8_t buffer[16];
    TEST_ASSERT_EQUAL(16, src->read(src, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL(15, buffer[15]);
    TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, 1016)); // over what is there
    TEST_ASSERT_EQUAL(16, src->read(src, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL((uint8_t)1016, buffer[0]);
    TEST_ASSERT_EQUAL(1, fake.gets);
    TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, 150000)); // asked for anew
    TEST_ASSERT_EQUAL(16, src->read(src, buffer, sizeof(buffer)));
    TEST_ASSERT_EQUAL(2, fake.gets);
    TEST_ASSERT_EQUAL(150000, fake.from);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, src->seek(src, FILE_BYTES + 1));
    TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, FILE_BYTES));
    TEST_ASSERT_EQUAL(0, src->read(src, buffer, sizeof(buffer)));
    src->close(src);
}

static void test_l16_becomes_wav(void)
{
    uint32_t rate = 0;
    unsigned channels = 0;
    TEST_ASSERT_TRUE(aka_dlna_l16_format("audio/L16;rate=48000;channels=1", &rate, &channels));
    TEST_ASSERT_EQUAL(48000, rate);
    TEST_ASSERT_EQUAL(1, channels);
    TEST_ASSERT_FALSE(aka_dlna_l16_format("audio/L16;channels=6", &rate, &channels));
    TEST_ASSERT_FALSE(aka_dlna_l16_format("audio/L16;rate=99999999999", &rate, &channels));
    TEST_ASSERT_FALSE(aka_dlna_l16_format("audio/L160", &rate, &channels));

    aka_src_t *inner = NULL;
    aka_dlna_answer_t answer;
    TEST_ASSERT_EQUAL(ESP_OK, aka_dlna_range_open("http://x/a", NULL, NULL, &inner, &answer));
    aka_src_t *wav = aka_dlna_l16_wrap(inner, 44100, 2);
    TEST_ASSERT_NOT_NULL(wav);
    TEST_ASSERT_EQUAL(FILE_BYTES + 44, wav->size(wav));
    uint8_t out[64];
    TEST_ASSERT_EQUAL(44, wav->read(wav, out, sizeof(out)));
    TEST_ASSERT_EQUAL_MEMORY("RIFF", out, 4);
    TEST_ASSERT_EQUAL_MEMORY("data", out + 36, 4);
    TEST_ASSERT_EQUAL(4, wav->read(wav, out, 4));
    const uint8_t swapped[] = {1, 0, 3, 2};
    TEST_ASSERT_EQUAL_MEMORY(swapped, out, 4);
    TEST_ASSERT_EQUAL(1, wav->read(wav, out, 1)); // half a sample
    TEST_ASSERT_EQUAL(5, out[0]);
    TEST_ASSERT_EQUAL(1, wav->read(wav, out, 8));
    TEST_ASSERT_EQUAL(4, out[0]);
    TEST_ASSERT_EQUAL(ESP_OK, wav->seek(wav, 44 + 101)); // an odd place
    TEST_ASSERT_EQUAL(1, wav->read(wav, out, 4));
    TEST_ASSERT_EQUAL(100, out[0]);
    wav->close(wav);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_play_goes_through_the_stream_and_logs);
    RUN_TEST(test_an_unreachable_address_and_a_bad_status);
    RUN_TEST(test_a_silent_server_is_given_up);
    RUN_TEST(test_a_newer_job_ends_the_wait_without_a_word);
    RUN_TEST(test_unsupported_and_no_memory);
    RUN_TEST(test_wav_goes_the_ranged_way);
    RUN_TEST(test_the_stream_saying_unsupported_tries_the_other_way);
    RUN_TEST(test_pause_resume_and_stop);
    RUN_TEST(test_seek_changes_to_the_ranged_source);
    RUN_TEST(test_seek_with_a_server_that_gives_no_parts);
    RUN_TEST(test_a_file_too_large_to_copy_cannot_be_seeked);
    RUN_TEST(test_a_server_that_stalls_is_not_waited_for_twice);
    RUN_TEST(test_a_stop_during_the_opening_keeps_the_player_quiet);
    RUN_TEST(test_a_trickling_server_cannot_hold_the_player);
    RUN_TEST(test_an_endless_header_is_given_up);
    RUN_TEST(test_a_long_read_shows_signs_of_life);
    RUN_TEST(test_a_fast_enough_server_is_never_given_up);
    RUN_TEST(test_a_seek_leaves_music_that_was_started_meanwhile);
    RUN_TEST(test_the_end_of_the_music_is_told_once);
    RUN_TEST(test_a_radio_that_ran_dry_goes_on);
    RUN_TEST(test_a_radio_that_ran_dry_leaves_other_music_alone);
    RUN_TEST(test_the_ranged_source_reads_and_seeks);
    RUN_TEST(test_l16_becomes_wav);
    return UNITY_END();
}
