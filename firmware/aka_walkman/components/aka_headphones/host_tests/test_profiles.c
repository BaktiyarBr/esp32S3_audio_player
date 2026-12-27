// E-4 and the profile half of E-1.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_hp_store.h"
#include "host_log.h"
#include "unity.h"

static aka_hp_list_t list;
static char text[4096];

void setUp(void)
{
    memset(&list, 0, sizeof(list));
    aka_host_log_reset();
}

void tearDown(void) {}

// A ParametricEQ.txt with `filters` peaking filters.
static const char *autoeq(int filters)
{
    int used = snprintf(text, sizeof(text), "Preamp: -6.2 dB\r\n");
    for (int i = 1; i <= filters; i++) {
        used += snprintf(text + used, sizeof(text) - (size_t)used,
                         "Filter %d: ON PK Fc %d Hz Gain -%d.5 dB Q 0.70\r\n", i, i * 100, i % 5);
    }
    return text;
}

static void test_autoeq_ten_filters(void)
{
    aka_hp_profile_t profile;
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_autoeq_parse(autoeq(10), "HD 600", &profile));
    TEST_ASSERT_EQUAL_STRING("HD 600", profile.name);
    TEST_ASSERT_EQUAL_FLOAT(-6.2f, profile.preamp_db);
    TEST_ASSERT_EQUAL(10, profile.bands);
    TEST_ASSERT_EQUAL_FLOAT(100, profile.band[0].hz);
    TEST_ASSERT_EQUAL_FLOAT(-1.5f, profile.band[0].gain_db);
    TEST_ASSERT_EQUAL_FLOAT(0.7f, profile.band[0].q);
    TEST_ASSERT_EQUAL_FLOAT(1000, profile.band[9].hz);
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "first 10"));
}

static void test_autoeq_twelve_filters(void)
{
    aka_hp_profile_t profile;
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_autoeq_parse(autoeq(12), "x", &profile));
    TEST_ASSERT_EQUAL(10, profile.bands);
    TEST_ASSERT_EQUAL_FLOAT(1000, profile.band[9].hz);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "12 filters, first 10 used"));
}

static void test_autoeq_clamps_and_keeps_a_positive_preamp(void)
{
    aka_hp_profile_t profile;
    TEST_ASSERT_EQUAL(ESP_OK,
                      aka_hp_autoeq_parse("Preamp: 3 dB\n"
                                          "Filter 1: ON PK Fc 5 Hz Gain 20 dB Q 9\n"
                                          "Filter 2: OFF PK Fc 100 Hz Gain 1 dB Q 1\n"
                                          "Filter 3: ON LSC Fc 105 Hz Gain 6.4 dB Q 0.7\n",
                                          "x", &profile));
    TEST_ASSERT_EQUAL_FLOAT(3, profile.preamp_db);
    TEST_ASSERT_EQUAL(1, profile.bands);
    TEST_ASSERT_EQUAL_FLOAT(AKA_DSP_HZ_MIN, profile.band[0].hz);
    TEST_ASSERT_EQUAL_FLOAT(AKA_DSP_GAIN_MAX_DB, profile.band[0].gain_db);
    TEST_ASSERT_EQUAL_FLOAT(AKA_DSP_Q_MAX, profile.band[0].q);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "not peaking"));
}

static void test_autoeq_rejects_nonsense(void)
{
    static const char *const BAD[] = {
        "",
        "hello\n",
        "Preamp: nan dB\n",
        "Preamp: inf dB\n",
        "Preamp: 1e30 dB\n",
        "Filter 1: ON PK Fc 100 Hz Gain 1 dB Q 0\n",
        "Filter 1: ON PK Fc 0 Hz Gain 1 dB Q 1\n",
        "Filter 1: ON PK Fc 100 Hz Gain nan dB Q 1\n",
        "Filter 1: ON PK Fc 1e30 Hz Gain 1 dB Q 1\n",
        "Filter 1: ON PK Fc 100 Hz Gain 1 dB\n",
        "Filter 1 ON PK Fc 100 Hz Gain 1 dB Q 1\n",
    };
    aka_hp_profile_t profile;
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_EQUAL_MESSAGE(ESP_ERR_INVALID_ARG, aka_hp_autoeq_parse(BAD[i], "x", &profile),
                                  BAD[i]);
    }
}

static const char *const TWO =
    "{\"profiles\": ["
    "{\"name\": \"IEM\", \"impedance\": [8, 31], \"gain\": \"low\", \"preamp\": -3,"
    " \"bands\": [{\"freq\": 1000, \"gain\": 2, \"q\": 1.4}], \"note\": {\"a\": [true, null]}},"
    "{\"name\": \"HD \\\"600\\\"\", \"impedance\": [200, 400]}"
    "]}";

static void test_json_profiles(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_profiles_parse(TWO, &list));
    TEST_ASSERT_EQUAL(2, list.count);
    TEST_ASSERT_EQUAL_STRING("IEM", list.item[0].name);
    TEST_ASSERT_TRUE(list.item[0].has_gain);
    TEST_ASSERT_EQUAL(AKA_CS43131_GAIN_LOW, list.item[0].gain);
    TEST_ASSERT_EQUAL_FLOAT(-3, list.item[0].preamp_db);
    TEST_ASSERT_EQUAL(1, list.item[0].bands);
    TEST_ASSERT_EQUAL_STRING("HD \"600\"", list.item[1].name);
    TEST_ASSERT_FALSE(list.item[1].has_gain);
    TEST_ASSERT_EQUAL(0, list.item[1].bands);
}

static void test_json_more_than_ten_bands(void)
{
    int used = snprintf(text, sizeof(text), "{\"profiles\":[{\"name\":\"x\",\"bands\":[");
    for (int i = 0; i < 12; i++) {
        used += snprintf(text + used, sizeof(text) - (size_t)used,
                         "%s{\"freq\":%d,\"gain\":1,\"q\":1}", i ? "," : "", 100 + i);
    }
    snprintf(text + used, sizeof(text) - (size_t)used, "]}]}");
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_profiles_parse(text, &list));
    TEST_ASSERT_EQUAL(10, list.item[0].bands);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "first 10 used"));
}

static void test_json_malformed_is_rejected(void)
{
    static const char *const BAD[] = {
        "",
        "{",
        "[]",
        "{}",
        "{\"profiles\": 1}",
        "{\"profiles\": [{\"name\": \"a\"}]} x",
        "{\"profiles\": [{\"name\": \"a\"},]",
        "{\"profiles\": [{\"name\": \"a}]}",
        "{\"profiles\": [{\"name\": \"a\", \"preamp\": nan}]}",
        "{\"profiles\": [{\"name\": \"a\", \"preamp\": 0x10}]}",
        "{\"profiles\": [], \"a\": [[[[[[[[[[1]]]]]]]]]]}",
    };
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_EQUAL_MESSAGE(ESP_ERR_INVALID_ARG, aka_hp_profiles_parse(BAD[i], &list),
                                  BAD[i]);
        TEST_ASSERT_EQUAL(0, list.count);
    }
}

static void test_json_nonsense_profile_is_left_out(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      aka_hp_profiles_parse(
                          "{\"profiles\":[{\"name\":\"a\",\"bands\":[{\"freq\":100,\"q\":0}]},"
                          "{\"name\":\"b\",\"preamp\":1e999},{\"gain\":\"low\"},"
                          "{\"name\":\"c\",\"gain\":\"max\"},{\"name\":\"d\"}]}",
                          &list));
    TEST_ASSERT_EQUAL(1, list.count);
    TEST_ASSERT_EQUAL_STRING("d", list.item[0].name);
}

static void test_what_a_rewrite_would_lose_is_noted(void)
{
    static const char *const LOSSY[] = {
        "{\"profiles\":[{\"name\":\"a\",\"bands\":[{\"freq\":100,\"q\":0}]}]}",
        "{\"profiles\":[{\"name\":\"a\"},{\"name\":\"a\"}]}",
    };
    for (size_t i = 0; i < sizeof(LOSSY) / sizeof(LOSSY[0]); i++) {
        TEST_ASSERT_EQUAL(ESP_OK, aka_hp_profiles_parse(LOSSY[i], &list));
        TEST_ASSERT_TRUE_MESSAGE(list.lossy, LOSSY[i]);
    }
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_profiles_parse(TWO, &list));
    TEST_ASSERT_FALSE(list.lossy);
}

static void test_json_escapes_in_a_name(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_profiles_parse(
                                  "{\"profiles\":[{\"name\":\"H\\u00e9 \\u20ac \\ud83c\\udfa7\"}]}",
                                  &list));
    TEST_ASSERT_EQUAL_STRING("H\xc3\xa9 \xe2\x82\xac \xf0\x9f\x8e\xa7", list.item[0].name);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      aka_hp_profiles_parse("{\"profiles\":[{\"name\":\"\\ud83c\"}]}", &list));
}

static void test_second_profile_for_250_ohm(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_profiles_parse(TWO, &list));
    const aka_hp_profile_t *chosen = aka_hp_list_select(&list, 250, "");
    TEST_ASSERT_EQUAL_PTR(&list.item[1], chosen);
    TEST_ASSERT_EQUAL_PTR(&list.item[0], aka_hp_list_select(&list, 16, ""));
    TEST_ASSERT_NULL(aka_hp_list_select(&list, 100, ""));
}

static void test_a_profile_picked_by_hand_is_preferred(void)
{
    TEST_ASSERT_EQUAL(ESP_OK,
                      aka_hp_profiles_parse(
                          "{\"profiles\":[{\"name\":\"A\",\"impedance\":[200,400]},"
                          "{\"name\":\"B\",\"impedance\":[200,400]}]}",
                          &list));
    TEST_ASSERT_EQUAL_PTR(&list.item[0], aka_hp_list_select(&list, 250, ""));
    char first[64];
    char second[64];
    aka_hp_prefer("", "B", first, sizeof(first));
    TEST_ASSERT_EQUAL_PTR(&list.item[1], aka_hp_list_select(&list, 250, first));
    aka_hp_prefer(first, "A", second, sizeof(second));
    TEST_ASSERT_EQUAL_STRING("A\nB", second);
    aka_hp_prefer(second, "B", first, sizeof(first));
    TEST_ASSERT_EQUAL_STRING("B\nA", first);
}

static void write_file(const char *path, const char *content)
{
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fputs(content, file);
    fclose(file);
}

static void test_import_and_save(void)
{
    (void)mkdir("in", 0775);
    write_file("in/HD 600.txt", autoeq(3));
    write_file("in/broken.txt", "Filter 1: ON PK Fc nonsense\n");
    write_file("in/readme.md", "no");
    aka_hp_import_t result;
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_store_import_dir("in", &list, &result));
    TEST_ASSERT_EQUAL(1, result.imported);
    TEST_ASSERT_EQUAL(1, result.failed);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_hp_store_import_dir("nowhere", &list, &result));

    // A range typed into the file survives a second import.
    list.item[0].ohm_min = 200;
    list.item[0].ohm_max = 400;
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_store_save("out/profiles.json", &list));
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_store_save("out/profiles.json", &list)); // over itself
    static aka_hp_list_t again;
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_store_load("out/profiles.json", &again));
    TEST_ASSERT_EQUAL(1, again.count);
    TEST_ASSERT_EQUAL_STRING("HD 600", again.item[0].name);
    TEST_ASSERT_EQUAL(3, again.item[0].bands);
    TEST_ASSERT_EQUAL_FLOAT(-6.2f, again.item[0].preamp_db);
    TEST_ASSERT_EQUAL(ESP_OK, aka_hp_store_import_file("in/HD 600.txt", &again));
    TEST_ASSERT_EQUAL(1, again.count);
    TEST_ASSERT_EQUAL_FLOAT(400, again.item[0].ohm_max);
}

static void test_missing_and_unreadable_files_differ(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_hp_store_load("none.json", &list));
    write_file("bad.json", "{\"profiles\": [");
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_hp_store_load("bad.json", &list));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_autoeq_ten_filters);
    RUN_TEST(test_autoeq_twelve_filters);
    RUN_TEST(test_autoeq_clamps_and_keeps_a_positive_preamp);
    RUN_TEST(test_autoeq_rejects_nonsense);
    RUN_TEST(test_json_profiles);
    RUN_TEST(test_json_more_than_ten_bands);
    RUN_TEST(test_json_malformed_is_rejected);
    RUN_TEST(test_json_nonsense_profile_is_left_out);
    RUN_TEST(test_what_a_rewrite_would_lose_is_noted);
    RUN_TEST(test_json_escapes_in_a_name);
    RUN_TEST(test_second_profile_for_250_ohm);
    RUN_TEST(test_a_profile_picked_by_hand_is_preferred);
    RUN_TEST(test_import_and_save);
    RUN_TEST(test_missing_and_unreadable_files_differ);
    return UNITY_END();
}
