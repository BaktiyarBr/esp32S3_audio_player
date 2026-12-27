// SlimProto frames in and out, the volume policy, and the small parsers.
#include <string.h>

#include "lyrion/messages.h"
#include "lyrion_proto.h"
#include "lyrion_ring.h"
#include "lyrion_text.h"
#include "lyrion_volume.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#define PARSE(fixture, msg) lyrion_proto_parse(fixture, sizeof(fixture), &(msg))

static void test_stream_start_is_decoded(void)
{
    lyrion_msg_t msg;
    PARSE(FIX_STRM_FLAC, msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_STRM_START, msg.type);
    TEST_ASSERT_EQUAL_CHAR('f', msg.start.format.format);
    TEST_ASSERT_EQUAL(1, msg.start.autostart);
    TEST_ASSERT_EQUAL(4096, msg.start.threshold);
    TEST_ASSERT_EQUAL(9000, msg.start.port);
    TEST_ASSERT_EQUAL(0, msg.start.ip4);
    TEST_ASSERT_EQUAL(18, msg.start.request_len);
    TEST_ASSERT_EQUAL_MEMORY("GET / HTTP/1.0\r\n\r\n", msg.start.request, 18);
}

static void test_commands_are_decoded(void)
{
    lyrion_msg_t msg;
    PARSE(FIX_STRM_STOP, msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_STRM_STOP, msg.type);
    PARSE(FIX_STRM_PAUSE, msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_STRM_PAUSE, msg.type);
    TEST_ASSERT_EQUAL(0, msg.value);
    PARSE(FIX_STRM_STATUS, msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_STRM_STATUS, msg.type);
    TEST_ASSERT_EQUAL_MEMORY("\x01\x02\x03\x04", &msg.value, 4); // echoed as sent
    PARSE(FIX_AUDG_FULL, msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_AUDG, msg.type);
    TEST_ASSERT_TRUE(msg.gain_adjust);
    TEST_ASSERT_EQUAL_HEX32(0x10000, msg.gain_left);
    PARSE(FIX_CONT, msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_CONT, msg.type);
    TEST_ASSERT_EQUAL(8192, msg.value);
    PARSE(FIX_CODC, msg);
    TEST_ASSERT_EQUAL_CHAR('m', msg.codec.format);
    PARSE(FIX_SETD_ASK, msg);
    TEST_ASSERT_TRUE(msg.setd_query);
    PARSE(FIX_SETD_NAME, msg);
    TEST_ASSERT_FALSE(msg.setd_query);
    TEST_ASSERT_EQUAL_STRING("Den", msg.setd_data);
}

static void test_short_and_unknown_frames_are_told_apart(void)
{
    lyrion_msg_t msg;
    lyrion_proto_parse(FIX_STRM_FLAC, 10, &msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_MALFORMED, msg.type);
    lyrion_proto_parse(FIX_AUDG_FULL, 12, &msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_MALFORMED, msg.type);
    lyrion_proto_parse((const uint8_t *)"ab", 2, &msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_MALFORMED, msg.type);
    lyrion_proto_parse((const uint8_t *)"grfe1234", 8, &msg);
    TEST_ASSERT_EQUAL(LYRION_MSG_UNKNOWN, msg.type);
}

static void test_hello_and_status_have_the_server_s_layout(void)
{
    uint8_t out[LYRION_PACKET_MAX];
    const lyrion_hello_t hello = {
        .mac = {2, 0, 0, 0, 0, 1}, .reconnect = true, .capabilities = "flc"};
    TEST_ASSERT_EQUAL(8 + 36 + 3, lyrion_proto_helo(out, sizeof(out), &hello));
    TEST_ASSERT_EQUAL_MEMORY("HELO\0\0\0\x27\x0c\0\x02\0\0\0\0\x01", out, 16);
    TEST_ASSERT_EQUAL_HEX8(0x40, out[32]);
    TEST_ASSERT_EQUAL_MEMORY("flc", out + 44, 3);
    const lyrion_stat_t stat = {.event = "STMs", .elapsed_ms = 2500};
    TEST_ASSERT_EQUAL(61, lyrion_proto_stat(out, sizeof(out), &stat));
    TEST_ASSERT_EQUAL_MEMORY("STAT\0\0\0\x35STMs", out, 12);
    TEST_ASSERT_EQUAL(2, out[8 + 40]);     // elapsed seconds
    TEST_ASSERT_EQUAL_HEX8(0xc4, out[8 + 46]); // 2500 = 0x09c4 ms
    TEST_ASSERT_EQUAL(0, lyrion_proto_stat(out, 60, &stat));
    TEST_ASSERT_EQUAL(18, lyrion_proto_ir(out, sizeof(out), 7, LYRION_IR_PAUSE));
    TEST_ASSERT_EQUAL_MEMORY("IR  \0\0\0\x0a\0\0\0\x07\0\0\x76\x89\x20\xdf", out, 18);
}

static void test_the_gain_never_asks_for_more_than_the_server_did(void)
{
    TEST_ASSERT_EQUAL(100, lyrion_proto_gain_volume(0x10000, 0x10000));
    TEST_ASSERT_EQUAL(0, lyrion_proto_gain_volume(0, 0x10000));
    TEST_ASSERT_EQUAL(30, lyrion_proto_gain_volume(2073, 2073)); // -30 dB
    TEST_ASSERT_EQUAL(100, lyrion_proto_gain_volume(0x40000, 0x40000));
    const int half = lyrion_proto_gain_volume(0x8000, 0x8000); // -6 dB
    TEST_ASSERT_TRUE(half >= 85 && half <= 86);
}

// One tick after the other for `ms`, returns the volume at the end.
static int run(lyrion_volume_t *v, int current, uint32_t *now, uint32_t ms)
{
    for (const uint32_t end = *now + ms; *now < end; *now += 20) {
        int set = LYRION_VOLUME_NONE;
        *v = lyrion_volume_tick(*v, current, *now, &set);
        current = set == LYRION_VOLUME_NONE ? current : set;
    }
    return current;
}

static void test_a_server_cannot_raise_the_volume_on_connecting(void)
{
    uint32_t now = 1000;
    lyrion_volume_t v = lyrion_volume_connect((lyrion_volume_t){0}, 30, now);
    v = lyrion_volume_server(v, 100, now);
    TEST_ASSERT_EQUAL(30, run(&v, 30, &now, 2000));
    v = lyrion_volume_server(v, 100, now); // still just connected
    now += 5000;
    v = lyrion_volume_server(v, 100, now); // the same again, at a track's start
    TEST_ASSERT_EQUAL(30, run(&v, 30, &now, 2000));
}

static void test_a_raise_on_the_server_comes_step_by_step(void)
{
    uint32_t now = 0;
    lyrion_volume_t v = lyrion_volume_connect((lyrion_volume_t){0}, 30, now);
    v = lyrion_volume_server(v, 40, now);
    now += 10000;
    v = lyrion_volume_server(v, 100, now);
    int current = run(&v, 30, &now, 1000);
    TEST_ASSERT_TRUE(current >= 39 && current <= 41); // about 10 steps a second
    current = run(&v, current, &now, 7000);
    TEST_ASSERT_EQUAL(100, current);
    v = lyrion_volume_server(v, 20, now); // down at once
    TEST_ASSERT_EQUAL(20, run(&v, current, &now, 20));
    TEST_ASSERT_EQUAL(30, lyrion_volume_leave(v, 100) == LYRION_VOLUME_NONE ? 30 : 0);
}

static void test_a_lowering_never_ends_louder(void)
{
    uint32_t now = 0;
    lyrion_volume_t v = lyrion_volume_connect((lyrion_volume_t){0}, 30, now);
    v = lyrion_volume_server(v, 100, now); // held back
    now += 10000;
    v = lyrion_volume_server(v, 90, now); // the slider moved down
    TEST_ASSERT_EQUAL(30, run(&v, 30, &now, 3000));
}

static void test_keys_and_the_settings_menu_win(void)
{
    uint32_t now = 10000;
    lyrion_volume_t v = lyrion_volume_connect((lyrion_volume_t){0}, 30, 0);
    v = lyrion_volume_server(v, 50, 0);
    v = lyrion_volume_user(v, 31, now);
    v = lyrion_volume_server(v, 90, now + 100); // the server's echo of the key
    TEST_ASSERT_EQUAL(31, run(&v, 31, &now, 3000));
    v = lyrion_volume_server(v, 95, now);
    TEST_ASSERT_EQUAL(36, run(&v, 31, &now, 500));
    // Turned down elsewhere while the climb is on: the climb ends.
    TEST_ASSERT_EQUAL(10, run(&v, 10, &now, 3000));
}

static void test_leaving_takes_back_what_the_server_raised(void)
{
    uint32_t now = 0;
    lyrion_volume_t v = lyrion_volume_connect((lyrion_volume_t){0}, 25, now);
    v = lyrion_volume_server(v, 20, now);
    now += 10000;
    v = lyrion_volume_server(v, 80, now);
    const int current = run(&v, 25, &now, 9000);
    TEST_ASSERT_EQUAL(80, current);
    TEST_ASSERT_EQUAL(25, lyrion_volume_leave(v, current));
    TEST_ASSERT_EQUAL(LYRION_VOLUME_NONE, lyrion_volume_leave(v, 40)); // chosen since
}

static void test_a_reconnection_keeps_the_user_s_volume(void)
{
    uint32_t now = 1000;
    lyrion_volume_t v = lyrion_volume_connect((lyrion_volume_t){0}, 30, now);
    v = lyrion_volume_server(v, 20, now);
    now += 10000;
    v = lyrion_volume_server(v, 90, now);
    int current = run(&v, 30, &now, 2000); // half way up
    v = lyrion_volume_hold(v);             // the server goes
    TEST_ASSERT_EQUAL(current, run(&v, current, &now, 3000));
    v = lyrion_volume_connect(v, current, now);
    TEST_ASSERT_EQUAL(30, lyrion_volume_leave(v, current));
    v = lyrion_volume_server(v, 90, now); // and cannot raise it on the way back
    TEST_ASSERT_EQUAL(current, run(&v, current, &now, 2000));
}

static void test_addresses(void)
{
    char host[LYRION_HOST_MAX];
    uint16_t port = 0;
    TEST_ASSERT_TRUE(lyrion_text_address("192.0.2.7", 3483, host, &port));
    TEST_ASSERT_EQUAL(3483, port);
    TEST_ASSERT_TRUE(lyrion_text_address("music.local:13483", 3483, host, &port));
    TEST_ASSERT_EQUAL_STRING("music.local", host);
    TEST_ASSERT_EQUAL(13483, port);
    TEST_ASSERT_FALSE(lyrion_text_address("", 3483, host, &port));
    TEST_ASSERT_FALSE(lyrion_text_address("a:0", 3483, host, &port));
    TEST_ASSERT_FALSE(lyrion_text_address("a:70000", 3483, host, &port));
    TEST_ASSERT_FALSE(lyrion_text_address("http://a", 3483, host, &port));
}

static void test_json_fields(void)
{
    static const char JSON[] =
        "{\"result\":{\"note\":\"a \\\"title\\\": no\",\"duration\":12.5,"
        "\"playlist_loop\":[{\"title\":\"Caf\\u00e9 \\ud83c\\udfb5 \\\"x\\\"\"}]}}";
    char text[64];
    TEST_ASSERT_TRUE(lyrion_text_json_string(JSON, "title", text, sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9 \xf0\x9f\x8e\xb5 \"x\"", text);
    TEST_ASSERT_TRUE(lyrion_text_json_string(JSON, "title", text, 5));
    TEST_ASSERT_EQUAL_STRING("Caf", text); // not half a character
    TEST_ASSERT_FALSE(lyrion_text_json_string(JSON, "artist", text, sizeof(text)));
    uint32_t ms = 0;
    TEST_ASSERT_TRUE(lyrion_text_json_milli(JSON, "duration", &ms));
    TEST_ASSERT_EQUAL(12500, ms);
}

static void test_radio_titles_are_taken_out_of_the_stream(void)
{
    uint8_t data[64] = "abcd";
    data[4] = 1; // a title block of 16 bytes
    memset(data + 5, 'T', 16);
    memcpy(data + 21, "efgh\0ij", 7);
    lyrion_icy_t icy = lyrion_icy_start(4);
    const size_t first = lyrion_icy_strip(&icy, data, 10); // cut inside the block
    TEST_ASSERT_EQUAL(4, first);
    const size_t rest = lyrion_icy_strip(&icy, data + 10, 18);
    TEST_ASSERT_EQUAL(6, rest);
    TEST_ASSERT_EQUAL_MEMORY("efghij", data + 10, 6);
}

static void test_the_ring_wraps(void)
{
    static uint8_t memory[8];
    lyrion_ring_t ring;
    lyrion_ring_init(&ring, memory, sizeof(memory));
    uint8_t *at = NULL;
    TEST_ASSERT_EQUAL(8, lyrion_ring_space(&ring, &at));
    memcpy(at, "abcdef", 6);
    lyrion_ring_commit(&ring, 6);
    char out[8];
    TEST_ASSERT_EQUAL(4, lyrion_ring_read(&ring, out, 4));
    TEST_ASSERT_EQUAL(2, lyrion_ring_space(&ring, &at));
    memcpy(at, "gh", 2);
    lyrion_ring_commit(&ring, 2);
    TEST_ASSERT_EQUAL(4, lyrion_ring_space(&ring, &at));
    memcpy(at, "ij", 2);
    lyrion_ring_commit(&ring, 2);
    TEST_ASSERT_EQUAL(6, lyrion_ring_read(&ring, out, 8));
    TEST_ASSERT_EQUAL_MEMORY("efghij", out, 6);
    TEST_ASSERT_EQUAL(0, lyrion_ring_read(&ring, out, 8));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_stream_start_is_decoded);
    RUN_TEST(test_commands_are_decoded);
    RUN_TEST(test_short_and_unknown_frames_are_told_apart);
    RUN_TEST(test_hello_and_status_have_the_server_s_layout);
    RUN_TEST(test_the_gain_never_asks_for_more_than_the_server_did);
    RUN_TEST(test_a_server_cannot_raise_the_volume_on_connecting);
    RUN_TEST(test_a_raise_on_the_server_comes_step_by_step);
    RUN_TEST(test_a_lowering_never_ends_louder);
    RUN_TEST(test_keys_and_the_settings_menu_win);
    RUN_TEST(test_leaving_takes_back_what_the_server_raised);
    RUN_TEST(test_a_reconnection_keeps_the_user_s_volume);
    RUN_TEST(test_addresses);
    RUN_TEST(test_json_fields);
    RUN_TEST(test_radio_titles_are_taken_out_of_the_stream);
    RUN_TEST(test_the_ring_wraps);
    return UNITY_END();
}
