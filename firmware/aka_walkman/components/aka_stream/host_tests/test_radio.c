// From `radio play` to sound, through underruns, pauses, other sources and
// failures (ticket 041, FR-2 to FR-5).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_radio_core.h"
#include "host_log.h"
#include "unity.h"

#define LIST "./card/stations.m3u"

static struct {
    uint32_t now;
    bool wifi_wanted;
    bool wifi_up;
    // the stream
    int streams_open;
    int opens;
    char url[AKA_STREAM_URL_MAX];
    aka_stream_info_t info;
    aka_stream_closed_fn closed; // of the source that is out
    void *closed_ctx;
    aka_src_t src;
    // the player
    bool busy;
    int plays;
    int stops;
    int resumes;
    esp_err_t play_result;
    char hint[8];
    // what is shown
    aka_session_info_t session;
    bool session_on;
    char toast[64];
} fake;

// ---------------- the fake stream ----------------

struct aka_stream {
    int unused;
};

esp_err_t aka_stream_open(const char *url, aka_stream_t **out)
{
    static struct aka_stream stream;
    snprintf(fake.url, sizeof(fake.url), "%s", url);
    fake.streams_open++;
    fake.opens++;
    fake.info = (aka_stream_info_t){.hint = ""};
    *out = &stream;
    return ESP_OK;
}

void aka_stream_close(aka_stream_t *stream)
{
    fake.streams_open -= stream != NULL ? 1 : 0;
}

void aka_stream_info(aka_stream_t *stream, aka_stream_info_t *out)
{
    (void)stream;
    *out = fake.info;
}

esp_err_t aka_stream_source(aka_stream_t *stream, aka_stream_closed_fn closed, void *ctx,
                            aka_src_t **out)
{
    (void)stream;
    fake.closed = closed;
    fake.closed_ctx = ctx;
    *out = &fake.src;
    return ESP_OK;
}

const char *aka_stream_error_text(aka_stream_error_t error)
{
    return error == AKA_STREAM_ERR_TLS           ? "tls error"
           : error == AKA_STREAM_ERR_UNSUPPORTED ? "unsupported"
           : error == AKA_STREAM_ERR_NO_MEMORY   ? "no memory"
                                                 : "server error";
}

// ---------------- the fake port ----------------

uint32_t aka_radio_port_now_ms(void)
{
    return fake.now;
}
void *aka_radio_port_alloc(size_t bytes)
{
    return malloc(bytes);
}
void aka_radio_port_free(void *memory)
{
    free(memory);
}
const char *aka_radio_port_list_path(void)
{
    return LIST;
}
void aka_radio_port_wifi(bool wanted)
{
    fake.wifi_wanted = wanted;
}
bool aka_radio_port_wifi_up(void)
{
    return fake.wifi_up;
}
bool aka_radio_port_player_busy(void)
{
    return fake.busy;
}

// The player closes a source it cannot use, or gives up.
static void close_source(bool ran_out)
{
    aka_stream_closed_fn closed = fake.closed;
    fake.closed = NULL;
    fake.busy = false;
    if (closed != NULL) {
        closed(fake.closed_ctx, ran_out);
    }
}

esp_err_t aka_radio_port_play(aka_src_t *src, const char *hint, const aka_session_info_t *info)
{
    (void)src;
    (void)info;
    snprintf(fake.hint, sizeof(fake.hint), "%s", hint);
    fake.plays++;
    if (fake.play_result != ESP_OK) {
        close_source(false);
        return fake.play_result;
    }
    fake.busy = true;
    return ESP_OK;
}

void aka_radio_port_stop_player(void)
{
    fake.stops++;
    close_source(false);
}

void aka_radio_port_resume_player(void)
{
    fake.resumes++;
}

void aka_radio_port_session(const aka_session_info_t *info)
{
    fake.session = *info;
    fake.session_on = true;
}

void aka_radio_port_session_end(void)
{
    fake.session_on = false;
}

void aka_radio_port_toast(const char *text)
{
    snprintf(fake.toast, sizeof(fake.toast), "%s", text);
}

// ---------------- the tests ----------------

static void command(aka_radio_op_t op, size_t index)
{
    aka_radio_core_command(&(aka_radio_cmd_t){.op = op, .index = index});
}

static void step_after(uint32_t ms)
{
    fake.now += ms;
    aka_radio_core_step();
}

static void ready(const char *title)
{
    fake.info = (aka_stream_info_t){
        .state = AKA_STREAM_READY, .hint = "mp3", .bitrate_kbps = 128, .name = "Server name"};
    snprintf(fake.info.title, sizeof(fake.info.title), "%s", title);
}

static void playing(size_t index)
{
    command(AKA_RADIO_PLAY, index);
    step_after(100); // Wi-Fi is up: opens
    ready("Song A");
    step_after(1900);
    TEST_ASSERT_EQUAL(AKA_RADIO_PLAYING, aka_radio_core_phase());
}

void setUp(void)
{
    aka_radio_core_end();
    memset(&fake, 0, sizeof(fake));
    fake.now = 5000;
    fake.wifi_up = true;
    mkdir("./card", 0775);
    unlink(LIST);
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_add(LIST, "One", "http://one/s"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_add(LIST, "Two", "http://two/s"));
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_play_waits_for_wifi_then_sounds(void)
{
    fake.wifi_up = false;
    command(AKA_RADIO_PLAY, 1);
    TEST_ASSERT_TRUE(fake.wifi_wanted);
    TEST_ASSERT_EQUAL_STRING("Connecting", fake.session.title);
    TEST_ASSERT_EQUAL_STRING("Two", fake.session.artist);
    TEST_ASSERT_EQUAL_STRING("radio", fake.session.source);
    step_after(3000);
    TEST_ASSERT_EQUAL(0, fake.opens);
    fake.wifi_up = true;
    step_after(100);
    TEST_ASSERT_EQUAL_STRING("http://two/s", fake.url);
    step_after(500);
    TEST_ASSERT_EQUAL(0, fake.plays);
    ready("Song A");
    step_after(500);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_EQUAL_STRING("mp3", fake.hint);
    TEST_ASSERT_EQUAL_STRING("Song A", fake.session.title);
    TEST_ASSERT_EQUAL_STRING("MP3 128k", fake.session.format);
    TEST_ASSERT_EQUAL(1, aka_radio_core_station());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: play n=1 name=Two"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: title=Song A"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: playing ms=4100"));
}

static void test_a_new_title_is_logged_once(void)
{
    playing(0);
    aka_host_log_reset();
    snprintf(fake.info.title, sizeof(fake.info.title), "Song B");
    step_after(200);
    step_after(200);
    const char *first = strstr(aka_host_log_text(), "radio: title=Song B");
    TEST_ASSERT_NOT_NULL(first);
    TEST_ASSERT_NULL(strstr(first + strlen("radio: title="), "title="));
    TEST_ASSERT_EQUAL_STRING("Song B", fake.session.title);
    TEST_ASSERT_EQUAL(400, fake.session.position_ms);
}

static void test_underrun_shows_buffering_and_goes_on(void)
{
    playing(0);
    fake.info.state = AKA_STREAM_WAITING;
    close_source(true);
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_BUFFERING, aka_radio_core_phase());
    step_after(100);
    TEST_ASSERT_EQUAL_STRING("Buffering", fake.session.title);
    step_after(60000); // the stream goes on trying for as long as it takes
    TEST_ASSERT_EQUAL(AKA_RADIO_BUFFERING, aka_radio_core_phase());
    ready("Song A");
    step_after(100);
    TEST_ASSERT_EQUAL(2, fake.plays);
    TEST_ASSERT_EQUAL(AKA_RADIO_PLAYING, aka_radio_core_phase());
}

static void test_stop(void)
{
    playing(0);
    command(AKA_RADIO_STOP, 0);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(-1, aka_radio_core_station());
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_FALSE(fake.busy);
    TEST_ASSERT_FALSE(fake.session_on);
    TEST_ASSERT_TRUE(fake.wifi_wanted); // held while the mode is on
    command(AKA_RADIO_QUIT, 0);
    TEST_ASSERT_FALSE(fake.wifi_wanted);
}

static void test_pause_disconnects_and_resumes_live(void)
{
    playing(0);
    command(AKA_RADIO_TOGGLE, 0);
    TEST_ASSERT_EQUAL(AKA_RADIO_PAUSED, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.session.state);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_PAUSED, aka_radio_core_phase());
    command(AKA_RADIO_TOGGLE, 0);
    TEST_ASSERT_EQUAL(AKA_RADIO_NETWORK, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(0, aka_radio_core_station());
}

static void test_next_and_prev_go_round_the_list(void)
{
    playing(1);
    command(AKA_RADIO_NEXT, 0);
    TEST_ASSERT_EQUAL(0, aka_radio_core_station());
    command(AKA_RADIO_PREV, 0);
    TEST_ASSERT_EQUAL(1, aka_radio_core_station());
}

static void test_another_source_takes_the_player(void)
{
    playing(0);
    const int stops = fake.stops;
    close_source(false); // a file was chosen
    fake.busy = true;
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(stops, fake.stops); // its sound is left alone
    TEST_ASSERT_FALSE(fake.wifi_wanted);
    TEST_ASSERT_EQUAL(0, fake.streams_open);
}

static void test_the_player_is_busy_when_the_data_is_there(void)
{
    command(AKA_RADIO_PLAY, 0);
    step_after(100);
    fake.busy = true;
    ready("");
    step_after(100);
    TEST_ASSERT_EQUAL(0, fake.plays);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
}

static void test_a_paused_radio_gives_way_too(void)
{
    playing(0);
    command(AKA_RADIO_TOGGLE, 0);
    fake.busy = true; // a file was chosen meanwhile
    step_after(500);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_FALSE(fake.session_on);
    TEST_ASSERT_FALSE(fake.wifi_wanted);
}

static void test_a_buffering_radio_gives_way_too(void)
{
    playing(0);
    fake.info.state = AKA_STREAM_WAITING;
    close_source(true);
    step_after(100);
    fake.busy = true;
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(0, fake.streams_open);
}

static void test_a_pause_from_outside_is_shown_and_undone(void)
{
    playing(0);
    command(AKA_RADIO_PLAYER_PAUSED, 0);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.session.state);
    step_after(3000);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.session.state);
    TEST_ASSERT_EQUAL(0, fake.session.position_ms);
    TEST_ASSERT_EQUAL(1, fake.streams_open); // kept, to go on with
    command(AKA_RADIO_TOGGLE, 0);
    TEST_ASSERT_EQUAL(1, fake.resumes);
    TEST_ASSERT_EQUAL(AKA_RADIO_PLAYING, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.session.state);
    command(AKA_RADIO_PLAYER_PAUSED, 0);
    command(AKA_RADIO_PLAYER_RESUMED, 0); // by whoever paused it
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.session.state);
}

static void test_a_stop_from_outside_ends_the_radio_quietly(void)
{
    playing(0);
    close_source(false); // nothing else took the player
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL_STRING("", fake.toast);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: stopped: player"));
}

static void test_a_player_error_is_said(void)
{
    playing(0);
    command(AKA_RADIO_PLAYER_FAILED, 0);
    close_source(false);
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL_STRING("Radio: playback failed", fake.toast);
}

static void fails_with(aka_stream_error_t error, const char *log, const char *toast)
{
    command(AKA_RADIO_PLAY, 0);
    step_after(100);
    fake.info = (aka_stream_info_t){
        .state = AKA_STREAM_FAILED, .error = error, .http_status = 404, .hint = ""};
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL(0, fake.streams_open);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), log));
    TEST_ASSERT_EQUAL_STRING(toast, fake.toast);
}

static void test_failures_are_said(void)
{
    fails_with(AKA_STREAM_ERR_TLS, "radio: tls error", "Radio: tls error");
    fails_with(AKA_STREAM_ERR_UNSUPPORTED, "radio: unsupported", "Radio: unsupported");
    fails_with(AKA_STREAM_ERR_HTTP, "radio: server error status=404", "Radio: server error");
    fails_with(AKA_STREAM_ERR_NO_MEMORY, "radio: no memory",
               "Not enough memory: turn Bluetooth off");
}

static void test_the_player_cannot_play_it(void)
{
    fake.play_result = ESP_ERR_NOT_SUPPORTED;
    command(AKA_RADIO_PLAY, 0);
    step_after(100);
    ready("");
    step_after(100);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: unsupported"));
}

static void test_timeouts(void)
{
    fake.wifi_up = false;
    command(AKA_RADIO_PLAY, 0);
    step_after(AKA_RADIO_NETWORK_TIMEOUT_MS);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL_STRING("Radio: no network", fake.toast);
    fake.wifi_up = true;
    command(AKA_RADIO_PLAY, 0);
    step_after(100);
    fake.info.state = AKA_STREAM_WAITING;
    step_after(AKA_RADIO_OPEN_TIMEOUT_MS);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_EQUAL_STRING("Radio: connect failed", fake.toast);
}

static void test_no_such_station(void)
{
    command(AKA_RADIO_PLAY, 2);
    TEST_ASSERT_EQUAL(AKA_RADIO_IDLE, aka_radio_core_phase());
    TEST_ASSERT_FALSE(fake.wifi_wanted);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "radio: no station n=2"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_play_waits_for_wifi_then_sounds);
    RUN_TEST(test_a_new_title_is_logged_once);
    RUN_TEST(test_underrun_shows_buffering_and_goes_on);
    RUN_TEST(test_stop);
    RUN_TEST(test_pause_disconnects_and_resumes_live);
    RUN_TEST(test_next_and_prev_go_round_the_list);
    RUN_TEST(test_another_source_takes_the_player);
    RUN_TEST(test_the_player_is_busy_when_the_data_is_there);
    RUN_TEST(test_failures_are_said);
    RUN_TEST(test_the_player_cannot_play_it);
    RUN_TEST(test_timeouts);
    RUN_TEST(test_no_such_station);
    RUN_TEST(test_a_paused_radio_gives_way_too);
    RUN_TEST(test_a_buffering_radio_gives_way_too);
    RUN_TEST(test_a_pause_from_outside_is_shown_and_undone);
    RUN_TEST(test_a_stop_from_outside_ends_the_radio_quietly);
    RUN_TEST(test_a_player_error_is_said);
    return UNITY_END();
}
