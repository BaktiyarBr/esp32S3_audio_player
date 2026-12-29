// The pieces of aka_clock that read text and files, and the built-in tone.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_clock_list.h"
#include "aka_clock_priv.h"
#include "aka_clock_tone.h"
#include "unity.h"

static struct {
    char paths[8][AKA_CLOCK_PATH_MAX];
    int count;
    int room;
    int closed;
} seen;

void *aka_clock_port_alloc(size_t bytes)
{
    return malloc(bytes);
}
void aka_clock_port_free(void *memory)
{
    free(memory);
}

void setUp(void)
{
    seen.count = 0;
    seen.room = 8;
    seen.closed = 0;
}

void tearDown(void) {}

static void test_times(void)
{
    uint8_t hour = 0;
    uint8_t minute = 0;
    TEST_ASSERT_TRUE(aka_clock_parse_time("7:05", &hour, &minute));
    TEST_ASSERT_EQUAL(7, hour);
    TEST_ASSERT_EQUAL(5, minute);
    TEST_ASSERT_TRUE(aka_clock_parse_time("23:59", &hour, &minute));
    static const char *const BAD[] = {"24:00", "7:60", "7:5", "0700", ":00", "a7:00", "", "7:00x"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(aka_clock_parse_time(BAD[i], &hour, &minute), BAD[i]);
    }
}

static void test_days(void)
{
    uint8_t days = 0;
    char text[AKA_CLOCK_DAYS_TEXT_MAX];
    TEST_ASSERT_TRUE(aka_clock_parse_days("mon,tue,wed,thu,fri,sat,sun", &days));
    TEST_ASSERT_EQUAL(AKA_CLOCK_ALL_DAYS, days);
    TEST_ASSERT_TRUE(aka_clock_parse_days("mon-fri", &days));
    TEST_ASSERT_EQUAL(0x3E, days);
    TEST_ASSERT_TRUE(aka_clock_parse_days("fri-mon", &days));
    aka_clock_format_days(days, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("mon,fri,sat,sun", text);
    TEST_ASSERT_TRUE(aka_clock_parse_days("daily", &days));
    aka_clock_format_days(days, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("daily", text);
    static const char *const BAD[] = {"", "monday", "mon,", ",mon", "mon-", "mo", "mon tue"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(aka_clock_parse_days(BAD[i], &days), BAD[i]);
    }
}

static void test_record_round_trip(void)
{
    const aka_clock_alarm_t alarm = {.used = true,
                                     .on = true,
                                     .hour = 6,
                                     .minute = 30,
                                     .days = 0x3E,
                                     .volume = 30,
                                     .source = "radio:A;B station"};
    char record[AKA_CLOCK_RECORD_MAX];
    TEST_ASSERT_TRUE(aka_clock_encode(&alarm, record, sizeof(record)));
    TEST_ASSERT_EQUAL_STRING("1;06:30;62;30;radio:A;B station", record);
    aka_clock_alarm_t read;
    TEST_ASSERT_TRUE(aka_clock_decode(record, &read));
    TEST_ASSERT_EQUAL_MEMORY(&alarm, &read, sizeof(alarm));
}

static void test_bad_records_are_empty_slots(void)
{
    static const char *const BAD[] = {"",
                                      "1",
                                      "1;07:00;62;30;",
                                      "2;07:00;62;30;last",
                                      "1;25:00;62;30;last",
                                      "1;07:00;0;30;last",
                                      "1;07:00;62;101;last",
                                      "1;07:00;62;30;/etc/x",
                                      "1;07:00;62;30;/sdcard/../x",
                                      "1;07:00;62;30;radio:",
                                      "1;07:00;99999999999;30;last"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        aka_clock_alarm_t read;
        TEST_ASSERT_FALSE_MESSAGE(aka_clock_decode(BAD[i], &read), BAD[i]);
        TEST_ASSERT_FALSE(read.used);
    }
}

// ---------------- folders and playlists ----------------

static bool add(void *ctx, const char *path)
{
    (void)ctx;
    if (seen.count >= seen.room) {
        return false;
    }
    snprintf(seen.paths[seen.count++], AKA_CLOCK_PATH_MAX, "%s", path);
    return true;
}

static void put(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs(text, file);
    fclose(file);
}

static void make_music(void)
{
    mkdir("./music", 0775);
    mkdir("./music/sub", 0775);
    put("./music/b.mp3", "x");
    put("./music/A.flac", "x");
    put("./music/cover.jpg", "x");
    put("./music/._b.mp3", "x");
    put("./music/sub/c.mp3", "x");
}

static void test_folder_in_name_order(void)
{
    make_music();
    TEST_ASSERT_EQUAL(2, aka_clock_list("./music", add, NULL));
    TEST_ASSERT_EQUAL_STRING("./music/A.flac", seen.paths[0]);
    TEST_ASSERT_EQUAL_STRING("./music/b.mp3", seen.paths[1]);
    TEST_ASSERT_EQUAL(0, aka_clock_list("./no-such", add, NULL));
}

static void test_playlist_entries(void)
{
    make_music();
    put("./music/list.m3u8",
        "\xEF\xBB\xBF#EXTM3U\r\nb.mp3\r\n\r\n#x\nsub\\c.mp3\ngone.mp3\nhttp://h/x.mp3\nA.flac");
    TEST_ASSERT_TRUE(aka_clock_is_playlist("./music/list.m3u8"));
    TEST_ASSERT_EQUAL(3, aka_clock_list("./music/list.m3u8", add, NULL));
    TEST_ASSERT_EQUAL_STRING("./music/b.mp3", seen.paths[0]);
    TEST_ASSERT_EQUAL_STRING("./music/sub/c.mp3", seen.paths[1]);
    TEST_ASSERT_EQUAL_STRING("./music/A.flac", seen.paths[2]);
}

static void test_a_full_queue_ends_the_list(void)
{
    make_music();
    seen.room = 1;
    TEST_ASSERT_EQUAL(1, aka_clock_list("./music", add, NULL));
}

// ---------------- the tone ----------------

static void closed(aka_src_t *src)
{
    (void)src;
    seen.closed++;
}

static uint32_t le32(const uint8_t *at)
{
    return at[0] | at[1] << 8 | at[2] << 16 | (uint32_t)at[3] << 24;
}

static void test_tone_is_a_quiet_wav(void)
{
    static aka_clock_tone_t tone;
    static uint8_t data[44 + 48000 * 4 * 2];
    aka_src_t *src = aka_clock_tone_init(&tone, closed);
    TEST_ASSERT_EQUAL(sizeof(data), src->read(src, data, sizeof(data)));
    TEST_ASSERT_EQUAL_MEMORY("RIFF", data, 4);
    TEST_ASSERT_EQUAL((uint32_t)src->size(src) - 8, le32(data + 4));
    TEST_ASSERT_EQUAL(48000, le32(data + 24));
    TEST_ASSERT_EQUAL((uint32_t)src->size(src) - 44, le32(data + 40));
    int peak = 0;
    for (size_t at = 44; at + 1 < sizeof(data); at += 2) {
        const int sample = abs((int16_t)(data[at] | data[at + 1] << 8));
        peak = sample > peak ? sample : peak;
    }
    TEST_ASSERT_EQUAL(8192, peak); // -12 dBFS
    TEST_ASSERT_EQUAL(ESP_OK, src->seek(src, (uint64_t)src->size(src) - 2));
    TEST_ASSERT_EQUAL(2, src->read(src, data, 16));
    TEST_ASSERT_EQUAL(0, src->read(src, data, 16));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, src->seek(src, (uint64_t)src->size(src) + 1));
    src->close(src);
    TEST_ASSERT_EQUAL(1, seen.closed);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_times);
    RUN_TEST(test_days);
    RUN_TEST(test_record_round_trip);
    RUN_TEST(test_bad_records_are_empty_slots);
    RUN_TEST(test_folder_in_name_order);
    RUN_TEST(test_playlist_entries);
    RUN_TEST(test_a_full_queue_ends_the_list);
    RUN_TEST(test_tone_is_a_quiet_wav);
    return UNITY_END();
}
