// aka_sd_join: what it accepts and what it rejects.
#include <string.h>

#include "aka_sd.h"
#include "unity.h"

#define BUFFER_BYTES 512
#define LONG_PATH_CHARS 300
#define PREFIX_CHARS 8 // "/sdcard/"

static char out[BUFFER_BYTES];

void setUp(void)
{
    strcpy(out, "untouched");
}

void tearDown(void) {}

static void expect_rejected(const char *path, esp_err_t expected)
{
    TEST_ASSERT_EQUAL_INT(expected, aka_sd_join(out, sizeof(out), path));
    TEST_ASSERT_EQUAL_STRING("untouched", out);
}

static void test_relative_path_is_accepted(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_join(out, sizeof(out), "a/b"));
    TEST_ASSERT_EQUAL_STRING("/sdcard/a/b", out);
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_join(out, sizeof(out), "/test.flac"));
    TEST_ASSERT_EQUAL_STRING("/sdcard/test.flac", out);
}

static void test_dots_inside_names_are_accepted(void)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_join(out, sizeof(out), "a..b/..c/d../.hidden"));
}

static void test_dot_dot_segments_are_rejected(void)
{
    expect_rejected("a/../b", ESP_ERR_INVALID_ARG);
    expect_rejected("..", ESP_ERR_INVALID_ARG);
    expect_rejected("../a", ESP_ERR_INVALID_ARG);
    expect_rejected("a/..", ESP_ERR_INVALID_ARG);
    expect_rejected("a\\..\\b", ESP_ERR_INVALID_ARG);
}

static void test_empty_path_is_rejected(void)
{
    expect_rejected("", ESP_ERR_INVALID_ARG);
    expect_rejected("/", ESP_ERR_INVALID_ARG);
    expect_rejected(NULL, ESP_ERR_INVALID_ARG);
}

static void test_length_limit(void)
{
    char path[LONG_PATH_CHARS + 1];
    memset(path, 'x', LONG_PATH_CHARS);
    path[LONG_PATH_CHARS] = '\0';
    expect_rejected(path, ESP_ERR_INVALID_SIZE);

    path[AKA_SD_PATH_MAX - PREFIX_CHARS + 1] = '\0'; // one byte too many
    expect_rejected(path, ESP_ERR_INVALID_SIZE);

    path[AKA_SD_PATH_MAX - PREFIX_CHARS] = '\0';
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_sd_join(out, sizeof(out), path));
    TEST_ASSERT_EQUAL_INT(AKA_SD_PATH_MAX, strlen(out));
}

static void test_small_buffer_is_rejected(void)
{
    char small[PREFIX_CHARS + 1];
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, aka_sd_join(small, sizeof(small), "a"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_relative_path_is_accepted);
    RUN_TEST(test_dots_inside_names_are_accepted);
    RUN_TEST(test_dot_dot_segments_are_rejected);
    RUN_TEST(test_empty_path_is_rejected);
    RUN_TEST(test_length_limit);
    RUN_TEST(test_small_buffer_is_rejected);
    return UNITY_END();
}
