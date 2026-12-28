// E-1: each server message changes the state as expected. The port is a fake
// that notes what the core asked for; the stream and decoder are set by hand.
#include <stdio.h>
#include <string.h>

#include "lyrion/messages.h"
#include "lyrion_core.h"
#include "unity.h"

static struct {
    uint32_t now;
    char sent[1024]; // "HELO STAT:STMf ..." of every packet
    char asked[256]; // what else was asked of the port, in order
    uint32_t ir;     // the last remote key
    lyrion_stream_t stream;
    lyrion_decode_t decode;
    int volume;
    aka_session_info_t info;
    bool resp_body; // the next send is the body of a RESP
} fake;

static lyrion_core_t core;

static void note(char *log, size_t size, const char *word)
{
    const size_t used = strlen(log);
    snprintf(log + used, size - used, "%s ", word);
}

#define ASKED(word) note(fake.asked, sizeof(fake.asked), word)

uint32_t lyrion_port_now_ms(void)
{
    return fake.now;
}

void lyrion_port_send(const void *data, size_t len)
{
    const uint8_t *p = data;
    if (fake.resp_body) {
        fake.resp_body = false;
        return;
    }
    TEST_ASSERT_TRUE(len >= 8);
    char word[16];
    if (memcmp(p, "STAT", 4) == 0) {
        snprintf(word, sizeof(word), "%.4s", (const char *)p + 8);
    } else {
        snprintf(word, sizeof(word), "%.4s", (const char *)p);
        word[strcspn(word, " ")] = '\0';
    }
    if (memcmp(p, "IR  ", 4) == 0) {
        fake.ir = (uint32_t)p[14] << 24 | (uint32_t)p[15] << 16 | (uint32_t)p[16] << 8 | p[17];
    }
    fake.resp_body = memcmp(p, "RESP", 4) == 0;
    note(fake.sent, sizeof(fake.sent), word);
}

void lyrion_port_stream_open(uint32_t ip4, uint16_t port, const char *request, size_t len,
                             bool wait)
{
    (void)ip4;
    (void)request;
    (void)len;
    TEST_ASSERT_EQUAL(9000, port);
    ASKED(wait ? "open-hold" : "open");
    fake.stream = (lyrion_stream_t){.open = true, .size = 65536};
}

void lyrion_port_stream_continue(uint32_t icy_interval)
{
    TEST_ASSERT_EQUAL(8192, icy_interval);
    ASKED("continue");
}

void lyrion_port_stream_close(void)
{
    ASKED("close");
    fake.stream = (lyrion_stream_t){0};
}

void lyrion_port_stream_status(lyrion_stream_t *out)
{
    *out = fake.stream;
}
void lyrion_port_take_output(void)
{
    ASKED("take");
}

void lyrion_port_decode_start(uint32_t serial, const lyrion_format_t *format)
{
    char word[16];
    snprintf(word, sizeof(word), "decode:%c", format->format);
    ASKED(word);
    fake.decode.serial = serial;
    fake.decode.done = false;
    fake.decode.error = LYRION_DECODE_OK;
}

void lyrion_port_decode_stop(bool flush)
{
    ASKED(flush ? "stop-flush" : "stop-keep");
}
void lyrion_port_decode_pause(bool on)
{
    ASKED(on ? "pause" : "resume");
}
void lyrion_port_decode_skip(uint32_t ms)
{
    (void)ms;
    ASKED("skip");
}
void lyrion_port_decode_status(lyrion_decode_t *out)
{
    *out = fake.decode;
}
int lyrion_port_volume(void)
{
    return fake.volume;
}
void lyrion_port_set_volume(int volume)
{
    fake.volume = volume;
}
void lyrion_port_publish(const aka_session_info_t *info)
{
    fake.info = *info;
}

bool lyrion_port_meta(const uint8_t mac[LYRION_MAC_BYTES], lyrion_meta_t *out)
{
    (void)mac;
    *out = (lyrion_meta_t){.title = "A Song", .artist = "Someone", .duration_ms = 9000};
    return true;
}

static void forget(void)
{
    fake.sent[0] = '\0';
    fake.asked[0] = '\0';
}

static void tick(uint32_t ms)
{
    fake.now += ms;
    lyrion_core_tick(&core);
}

#define MESSAGE(fixture) lyrion_core_message(&core, fixture, sizeof(fixture))

void setUp(void)
{
    static const uint8_t MAC[LYRION_MAC_BYTES] = {2, 0, 0, 0, 0, 1};
    memset(&fake, 0, sizeof(fake));
    fake.now = 100000;
    fake.volume = 30;
    lyrion_core_init(&core, MAC);
    lyrion_core_connected(&core);
}

void tearDown(void) {}

static void headers_and_data(uint32_t fill, bool done)
{
    fake.stream.headers = true;
    fake.stream.header = "HTTP/1.0 200 OK\r\n\r\n";
    fake.stream.header_len = 19;
    fake.stream.fill = fill;
    fake.stream.done = done;
}

static void heard(uint32_t serial, uint32_t elapsed_ms)
{
    fake.decode.opened = true;
    fake.decode.rate = 44100;
    fake.decode.bits = 16;
    fake.decode.heard_serial = serial;
    fake.decode.elapsed_ms = elapsed_ms;
    fake.decode.buffered_ms = 2000;
}

static void test_hello_goes_out_on_connecting(void)
{
    TEST_ASSERT_EQUAL_STRING("HELO ", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake.info.state);
    TEST_ASSERT_EQUAL_STRING("lyrion", fake.info.source);
}

static void test_a_stream_is_fetched_decoded_and_reported(void)
{
    forget();
    MESSAGE(FIX_STRM_FLAC);
    TEST_ASSERT_EQUAL_STRING("take open ", fake.asked);
    TEST_ASSERT_EQUAL_STRING("STMf STMc ", fake.sent);
    forget();
    headers_and_data(1000, false);
    tick(20); // less than the 4 KB asked for
    TEST_ASSERT_EQUAL_STRING("RESP ", fake.sent);
    TEST_ASSERT_EQUAL_STRING("", fake.asked);
    fake.stream.fill = 5000;
    tick(20);
    TEST_ASSERT_EQUAL_STRING("decode:f ", fake.asked);
    forget();
    heard(1, 100);
    tick(20);
    TEST_ASSERT_EQUAL_STRING("STMs ", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.info.state);
    TEST_ASSERT_EQUAL_STRING("A Song", fake.info.title);
    TEST_ASSERT_EQUAL_STRING("Someone", fake.info.artist);
    TEST_ASSERT_EQUAL_STRING("FLAC 16/44.1", fake.info.format);
    TEST_ASSERT_EQUAL(9000, fake.info.duration_ms);
    forget();
    tick(1000);
    TEST_ASSERT_EQUAL_STRING("STMt ", fake.sent);
}

static void start_playing(void)
{
    MESSAGE(FIX_STRM_FLAC);
    headers_and_data(5000, false);
    tick(20);
    heard(1, 100);
    tick(20);
    forget();
}

static void test_the_next_track_follows_without_cutting_this_one(void)
{
    start_playing();
    heard(1, 5000);
    fake.stream.done = true;
    fake.decode.done = true;
    tick(20);
    TEST_ASSERT_EQUAL_STRING("DSCO STMd ", fake.sent);
    forget();
    MESSAGE(FIX_STRM_FLAC);
    TEST_ASSERT_EQUAL_STRING("open ", fake.asked); // no stop, no flush
    headers_and_data(5000, false);
    tick(20);
    TEST_ASSERT_EQUAL_STRING("open decode:f ", fake.asked);
    tick(1000);
    TEST_ASSERT_EQUAL(5000, fake.info.position_ms); // the first is still heard
    forget();
    heard(2, 0);
    tick(20);
    TEST_ASSERT_TRUE(strstr(fake.sent, "STMs") != NULL);
}

static void test_the_end_of_the_last_track_is_reported_once(void)
{
    start_playing();
    fake.stream.done = true;
    fake.decode.done = true;
    fake.decode.drained = true;
    tick(20);
    tick(20);
    TEST_ASSERT_EQUAL_STRING("DSCO STMd STMu ", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake.info.state);
}

static void test_pause_unpause_and_stop(void)
{
    start_playing();
    MESSAGE(FIX_STRM_PAUSE);
    TEST_ASSERT_EQUAL_STRING("pause ", fake.asked);
    TEST_ASSERT_EQUAL_STRING("STMp ", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_PAUSED, fake.info.state);
    forget();
    MESSAGE(FIX_STRM_UNPAUSE);
    TEST_ASSERT_EQUAL_STRING("resume ", fake.asked);
    TEST_ASSERT_EQUAL_STRING("STMr ", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_PLAYING, fake.info.state);
    forget();
    MESSAGE(FIX_STRM_STOP);
    TEST_ASSERT_EQUAL_STRING("stop-flush close ", fake.asked);
    TEST_ASSERT_EQUAL_STRING("STMf ", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake.info.state);
}

static void test_a_status_request_is_answered_with_the_server_s_stamp(void)
{
    forget();
    MESSAGE(FIX_STRM_STATUS);
    TEST_ASSERT_EQUAL_STRING("STMt ", fake.sent);
}

static void test_a_synchronised_start_waits_for_the_unpause(void)
{
    MESSAGE(FIX_STRM_PCM);
    forget();
    headers_and_data(5000, false);
    tick(20);
    TEST_ASSERT_EQUAL_STRING("RESP STMl ", fake.sent);
    TEST_ASSERT_EQUAL_STRING("", fake.asked);
    MESSAGE(FIX_STRM_UNPAUSE);
    TEST_ASSERT_TRUE(strstr(fake.asked, "decode:p") != NULL);
}

static void test_an_unknown_codec_is_said_and_shown(void)
{
    start_playing();
    fake.decode.error = LYRION_DECODE_UNSUPPORTED;
    fake.decode.done = true;
    tick(20);
    TEST_ASSERT_EQUAL_STRING("STMn ", fake.sent);
    TEST_ASSERT_EQUAL_STRING("Unsupported format", fake.info.title);
    fake.decode.error = LYRION_DECODE_NO_MEMORY;
    setUp();
    start_playing();
    fake.decode.error = LYRION_DECODE_NO_MEMORY;
    tick(20);
    TEST_ASSERT_EQUAL_STRING("Not enough memory", fake.info.title);
}

static void test_the_volume_on_connecting_and_after(void)
{
    MESSAGE(FIX_AUDG_FULL); // full volume, at once
    tick(100);
    TEST_ASSERT_EQUAL(30, fake.volume);
    tick(5000);
    MESSAGE(FIX_AUDG_QUIET);
    TEST_ASSERT_TRUE(fake.volume < 30);
    const int quiet = fake.volume;
    MESSAGE(FIX_AUDG_FULL);
    TEST_ASSERT_TRUE(fake.volume <= quiet + 1);
    for (int i = 0; i < 100; i++) {
        tick(100);
    }
    TEST_ASSERT_EQUAL(100, fake.volume);
    lyrion_core_leave(&core);
    TEST_ASSERT_EQUAL(30, fake.volume); // what the user had chosen
}

static void test_keys_go_to_the_server_as_remote_keys(void)
{
    start_playing();
    lyrion_core_key(&core, LYRION_KEY_PLAY_PAUSE, 0);
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_PAUSE, fake.ir);
    MESSAGE(FIX_STRM_PAUSE);
    lyrion_core_key(&core, LYRION_KEY_PLAY_PAUSE, 0);
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_PLAY, fake.ir);
    lyrion_core_key(&core, LYRION_KEY_NEXT, 0);
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_NEXT, fake.ir);
    lyrion_core_key(&core, LYRION_KEY_PREV, 0);
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_PREV, fake.ir);
    fake.volume = 29; // set by the session's handler before the core hears of it
    lyrion_core_key(&core, LYRION_KEY_VOLUME, -1);
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_VOLUME_DOWN, fake.ir);
}

static void test_a_timed_unpause_holds_the_output_until_then(void)
{
    uint8_t unpause[sizeof(FIX_STRM_UNPAUSE)];
    memcpy(unpause, FIX_STRM_UNPAUSE, sizeof(unpause));
    MESSAGE(FIX_STRM_PCM);
    headers_and_data(5000, false);
    tick(20);
    const uint32_t at = fake.now + 500;
    for (int i = 0; i < 4; i++) {
        unpause[18 + i] = (uint8_t)(at >> (24 - 8 * i));
    }
    forget();
    MESSAGE(unpause);
    TEST_ASSERT_EQUAL_STRING("pause decode:p pause ", fake.asked);
    forget();
    tick(400);
    TEST_ASSERT_EQUAL_STRING("", fake.asked);
    tick(200);
    TEST_ASSERT_EQUAL_STRING("resume ", fake.asked);
}

static void test_a_finished_playlist_is_not_paused_by_a_local_track(void)
{
    start_playing();
    fake.stream.done = true;
    fake.decode.done = true;
    fake.decode.drained = true;
    tick(20);
    fake.ir = 0;
    lyrion_core_yield(&core);
    TEST_ASSERT_EQUAL_HEX32(0, fake.ir);
}

static void test_a_local_track_during_a_timed_wait_pauses_the_server(void)
{
    start_playing();
    MESSAGE(FIX_STRM_PAUSE);
    core.resume_at_ms = fake.now + 500; // as a timed pause or unpause leaves it
    lyrion_core_yield(&core);
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_PAUSE, fake.ir);
}

static void test_a_local_track_takes_over_and_a_lost_server_stops(void)
{
    start_playing();
    lyrion_core_yield(&core);
    TEST_ASSERT_EQUAL_STRING("stop-keep close ", fake.asked); // the output is not ours
    TEST_ASSERT_EQUAL_HEX32(LYRION_IR_PAUSE, fake.ir);
    setUp();
    start_playing();
    lyrion_core_lost(&core);
    TEST_ASSERT_EQUAL_STRING("stop-flush close ", fake.asked);
    TEST_ASSERT_EQUAL_STRING("", fake.sent);
    TEST_ASSERT_EQUAL(AKA_SESSION_STOPPED, fake.info.state);
}

static void test_the_name_and_a_held_stream(void)
{
    forget();
    MESSAGE(FIX_SETD_ASK);
    MESSAGE(FIX_SETD_NAME);
    TEST_ASSERT_EQUAL_STRING("SETD SETD ", fake.sent);
    TEST_ASSERT_EQUAL_STRING("Den", core.name);
    MESSAGE(FIX_STRM_FLAC);
    core.autostart = 3; // as a strm with autostart 3 leaves it
    forget();
    MESSAGE(FIX_CONT);
    TEST_ASSERT_EQUAL_STRING("continue ", fake.asked);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_hello_goes_out_on_connecting);
    RUN_TEST(test_a_stream_is_fetched_decoded_and_reported);
    RUN_TEST(test_the_next_track_follows_without_cutting_this_one);
    RUN_TEST(test_the_end_of_the_last_track_is_reported_once);
    RUN_TEST(test_pause_unpause_and_stop);
    RUN_TEST(test_a_status_request_is_answered_with_the_server_s_stamp);
    RUN_TEST(test_a_synchronised_start_waits_for_the_unpause);
    RUN_TEST(test_an_unknown_codec_is_said_and_shown);
    RUN_TEST(test_the_volume_on_connecting_and_after);
    RUN_TEST(test_keys_go_to_the_server_as_remote_keys);
    RUN_TEST(test_a_timed_unpause_holds_the_output_until_then);
    RUN_TEST(test_a_finished_playlist_is_not_paused_by_a_local_track);
    RUN_TEST(test_a_local_track_during_a_timed_wait_pauses_the_server);
    RUN_TEST(test_a_local_track_takes_over_and_a_lost_server_stops);
    RUN_TEST(test_the_name_and_a_held_stream);
    return UNITY_END();
}
