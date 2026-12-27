// Tokens typed at the console are neither echoed nor kept in the line, and the
// command still gets them. The console's own line and split code; the wraps are
// called here by name.
#include <string.h>

#include "aka_scrobble_mask.h"
#include "aka_settings.h"
#include "unity.h"

static aka_line_t line;
static char echo[512]; // every byte the console would show while typing
static aka_console_args_t args;

aka_line_event_t __real_aka_console_line_feed(aka_line_t *typed, uint8_t byte)
{
    return aka_console_line_feed(typed, byte);
}

aka_console_split_result_t __real_aka_console_split(const char *text, aka_console_args_t *out)
{
    return aka_console_split(text, out);
}

const aka_setting_t *aka_settings_find(const char *key)
{
    static const aka_setting_t secret = {.key = "lb_token", .flags = AKA_SETTING_SECRET};
    static const aka_setting_t plain = {.key = "scrobble_url"};
    if (strcmp(key, "lb_token") == 0) {
        return &secret;
    }
    return strcmp(key, "scrobble_url") == 0 ? &plain : NULL;
}

void setUp(void)
{
    line = (aka_line_t){0};
    echo[0] = '\0';
}

void tearDown(void) {}

static void type(const char *text)
{
    for (const char *c = text; *c != '\0'; c++) {
        const aka_line_event_t event = __wrap_aka_console_line_feed(&line, (uint8_t)*c);
        if (event == AKA_LINE_ADDED) {
            strncat(echo, c, 1);
        }
    }
}

static const char *run(void)
{
    TEST_ASSERT_EQUAL(AKA_CONSOLE_SPLIT_OK, __wrap_aka_console_split(line.text, &args));
    TEST_ASSERT_GREATER_OR_EQUAL(1, args.argc);
    return args.argv[args.argc - 1];
}

static void test_a_token_is_hidden_and_still_arrives(void)
{
    type("settings set lb_token abc-123-xyz");
    TEST_ASSERT_EQUAL_STRING("settings set lb_token ", echo);
    TEST_ASSERT_NULL(strstr(line.text, "abc"));
    TEST_ASSERT_EQUAL_STRING("abc-123-xyz", run());
    TEST_ASSERT_EQUAL(4, args.argc);
}

static void test_quotes_and_backspace(void)
{
    type("settings set lb_token \"abX\b\bcd ef\"");
    TEST_ASSERT_NULL(strstr(line.text, "cd"));
    TEST_ASSERT_EQUAL_STRING("acd ef", run());
}

static void test_erasing_it_all_and_typing_again(void)
{
    type("settings set lb_token ab\b\bcd");
    TEST_ASSERT_EQUAL_STRING("cd", run());
}

static void test_a_mistyped_key_is_hidden_too(void)
{
    type("settings set lb_tokne abc");
    TEST_ASSERT_NULL(strstr(echo, "abc"));
    TEST_ASSERT_NULL(strstr(line.text, "abc"));
}

static void test_other_lines_are_left_alone(void)
{
    type("settings set scrobble_url http://10.0.0.2:8100");
    TEST_ASSERT_EQUAL_STRING(line.text, echo);
    TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:8100", run());
    setUp();
    type("play /sdcard/settings set lb_token");
    TEST_ASSERT_EQUAL_STRING(line.text, echo);
}

static void test_the_next_line_does_not_get_the_last_secret(void)
{
    type("settings set lb_token abc");
    run();
    line = (aka_line_t){0}; // the console's reset
    echo[0] = '\0';
    type("status");
    TEST_ASSERT_EQUAL_STRING("status", run());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_token_is_hidden_and_still_arrives);
    RUN_TEST(test_quotes_and_backspace);
    RUN_TEST(test_erasing_it_all_and_typing_again);
    RUN_TEST(test_a_mistyped_key_is_hidden_too);
    RUN_TEST(test_other_lines_are_left_alone);
    RUN_TEST(test_the_next_line_does_not_get_the_last_secret);
    return UNITY_END();
}
