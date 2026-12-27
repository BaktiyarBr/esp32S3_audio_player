// E-1: what cannot be trusted from outside: the server's messages, its status
// answer and the setting.
#include <string.h>

#include "aka_snap_json.h"
#include "aka_snap_proto.h"
#include "aka_snap_session.h"
#include "fixtures.h"

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_a_header_is_read_as_it_is_written(void)
{
    const aka_snap_header_t header = {.type = AKA_SNAP_TIME, .id = 513, .refers_to = 7,
                                      .sent_us = 12345678901LL, .received_us = -1500000,
                                      .size = 8};
    uint8_t bytes[AKA_SNAP_HEADER_BYTES];
    aka_snap_header_write(bytes, &header);
    aka_snap_header_t read;
    aka_snap_header_read(bytes, &read);
    TEST_ASSERT_EQUAL(header.type, read.type);
    TEST_ASSERT_EQUAL(header.id, read.id);
    TEST_ASSERT_EQUAL(header.refers_to, read.refers_to);
    TEST_ASSERT_TRUE(header.sent_us == read.sent_us);
    TEST_ASSERT_TRUE(header.received_us == read.received_us);
    TEST_ASSERT_EQUAL(header.size, read.size);
}

static void test_the_recorded_settings_are_read(void)
{
    fixture_t message = fixture("settings_mute.bin");
    aka_snap_settings_t settings;
    TEST_ASSERT_EQUAL(AKA_SNAP_SERVER_SETTINGS, message.header.type);
    TEST_ASSERT_EQUAL(ESP_OK, aka_snap_parse_settings(message.payload, message.header.size,
                                                      &settings));
    TEST_ASSERT_EQUAL(80, settings.volume);
    TEST_ASSERT_EQUAL(1000, settings.buffer_ms);
    TEST_ASSERT_EQUAL(20, settings.latency_ms);
    TEST_ASSERT_TRUE(settings.muted);
    free(message.payload);
}

static esp_err_t settings_of(const char *json, aka_snap_settings_t *out)
{
    uint8_t payload[256] = {0};
    const size_t len = strlen(json);
    payload[0] = (uint8_t)len;
    memcpy(payload + 4, json, len);
    return aka_snap_parse_settings(payload, 4 + len, out);
}

static void test_a_volume_out_of_range_is_refused_not_clamped(void)
{
    aka_snap_settings_t settings;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, settings_of("{\"volume\":101}", &settings));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, settings_of("{\"volume\":-1}", &settings));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, settings_of("{\"volume\":\"100\"}", &settings));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, settings_of("{}", &settings));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, settings_of("", &settings));
    TEST_ASSERT_EQUAL(ESP_OK,
                      settings_of("{\"volume\":5,\"bufferMs\":999999,\"latency\":-99999}",
                                  &settings));
    TEST_ASSERT_EQUAL(8000, settings.buffer_ms);
    TEST_ASSERT_EQUAL(-5000, settings.latency_ms);
}

// Every message cut at every length, in a buffer of just that size: the parsers
// refuse it and read nothing behind it.
static void test_a_cut_message_is_refused(void)
{
    static const char *const names[] = {"settings.bin", "codec_opus.bin", "chunk_opus.bin",
                                        "time.bin"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        fixture_t message = fixture(names[i]);
        for (size_t len = 0; len < message.header.size; len++) {
            uint8_t *cut = malloc(len + 1);
            memcpy(cut, message.payload, len);
            aka_snap_settings_t settings;
            aka_snap_codec_header_t codec;
            aka_snap_chunk_t chunk;
            int64_t latency = 0;
            esp_err_t err = ESP_OK;
            switch (message.header.type) {
            case AKA_SNAP_SERVER_SETTINGS:
                err = aka_snap_parse_settings(cut, len, &settings);
                break;
            case AKA_SNAP_CODEC_HEADER:
                err = aka_snap_parse_codec_header(cut, len, &codec);
                break;
            case AKA_SNAP_WIRE_CHUNK:
                err = aka_snap_parse_chunk(cut, len, &chunk);
                break;
            default:
                err = aka_snap_parse_time(cut, len, &latency);
                break;
            }
            TEST_ASSERT_EQUAL_MESSAGE(ESP_ERR_INVALID_SIZE, err, names[i]);
            free(cut);
        }
        free(message.payload);
    }
}

static void test_the_codec_name_is_safe_to_print(void)
{
    const uint8_t payload[] = {4, 0, 0, 0, 'a', '\n', 0x1b, 'b', 0, 0, 0, 0};
    aka_snap_codec_header_t codec;
    TEST_ASSERT_EQUAL(ESP_OK, aka_snap_parse_codec_header(payload, sizeof(payload), &codec));
    TEST_ASSERT_EQUAL_STRING("a??b", codec.codec);
}

static void test_the_messages_to_the_server(void)
{
    uint8_t out[512];
    aka_snap_header_t header;
    size_t len = aka_snap_build_client_info(out, sizeof(out), 42, true, 5000000);
    aka_snap_header_read(out, &header);
    TEST_ASSERT_EQUAL(AKA_SNAP_CLIENT_INFO, header.type);
    TEST_ASSERT_EQUAL(len, AKA_SNAP_HEADER_BYTES + header.size);
    const char *json = "{\"muted\":true,\"volume\":42}";
    TEST_ASSERT_EQUAL_MEMORY(json, out + AKA_SNAP_HEADER_BYTES + 4, strlen(json));
    len = aka_snap_build_time(out, sizeof(out), 9, 5000000);
    aka_snap_header_read(out, &header);
    TEST_ASSERT_EQUAL(9, header.id);
    TEST_ASSERT_EQUAL(AKA_SNAP_HEADER_BYTES + 8, len);
    TEST_ASSERT_EQUAL(0, aka_snap_build_time(out, AKA_SNAP_HEADER_BYTES + 7, 1, 0));
    TEST_ASSERT_EQUAL(0, aka_snap_build_hello(out, 100, "02:00:00:00:00:01", "1.0", 0));
}

static void test_the_stream_of_the_player_is_found_in_the_status(void)
{
    const char *json =
        "{\"id\":1,\"result\":{\"server\":{\"groups\":["
        "{\"clients\":[{\"id\":\"02:00:00:00:00:02\"}],\"stream_id\":\"other\"},"
        "{\"clients\":[{\"host\":{\"ip\":\"x]}\"},\"id\":\"02:00:00:00:00:01\"}],"
        "\"stream_id\":\"Caf\\u00e9 \\\"1\\\"\"}]}}}";
    char name[64] = "";
    TEST_ASSERT_TRUE(aka_snap_find_stream(json, strlen(json), "02:00:00:00:00:01", name,
                                          sizeof(name)));
    TEST_ASSERT_EQUAL_STRING("Caf? \"1\"", name);
    TEST_ASSERT_FALSE(aka_snap_find_stream(json, strlen(json), "02:00:00:00:00:03", name,
                                           sizeof(name)));
}

static void test_a_damaged_or_deep_status_is_not_read_past_its_end(void)
{
    const char *json = "{\"result\":{\"server\":{\"groups\":[{\"clients\":[{\"id\":\"m\"}],"
                       "\"stream_id\":\"s\"}]}}}";
    char name[8];
    for (size_t len = 0; len < strlen(json) - 5; len++) {
        char *cut = malloc(len + 1);
        memcpy(cut, json, len);
        (void)aka_snap_find_stream(cut, len, "m", name, sizeof(name));
        free(cut);
    }
    static char deep[20000];
    memset(deep, '[', sizeof(deep));
    TEST_ASSERT_FALSE(aka_snap_find_stream(deep, sizeof(deep), "m", name, sizeof(name)));
}

static void expect_server(const char *text, const char *host, int port)
{
    char out[64] = "x";
    uint16_t number = 0;
    TEST_ASSERT_EQUAL_MESSAGE(ESP_OK, aka_snap_parse_server(text, out, sizeof(out), &number),
                              text);
    TEST_ASSERT_EQUAL_STRING(host, out);
    TEST_ASSERT_EQUAL(port, number);
}

static void test_the_server_setting(void)
{
    expect_server("", "", 1704);
    expect_server("''", "", 1704);
    expect_server("music.local", "music.local", 1704);
    expect_server("192.0.2.7:1800", "192.0.2.7", 1800);
    static const char *const bad[] = {":1704",   "host:",     "host:0",      "host:65536",
                                      "host:1x", "a b",       "http://host", "fe80::1",
                                      "host\n",  "host:4294967297"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char host[64];
        uint16_t port = 0;
        TEST_ASSERT_EQUAL_MESSAGE(ESP_ERR_INVALID_ARG,
                                  aka_snap_parse_server(bad[i], host, sizeof(host), &port),
                                  bad[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_header_is_read_as_it_is_written);
    RUN_TEST(test_the_recorded_settings_are_read);
    RUN_TEST(test_a_volume_out_of_range_is_refused_not_clamped);
    RUN_TEST(test_a_cut_message_is_refused);
    RUN_TEST(test_the_codec_name_is_safe_to_print);
    RUN_TEST(test_the_messages_to_the_server);
    RUN_TEST(test_the_stream_of_the_player_is_found_in_the_status);
    RUN_TEST(test_a_damaged_or_deep_status_is_not_read_past_its_end);
    RUN_TEST(test_the_server_setting);
    return UNITY_END();
}
