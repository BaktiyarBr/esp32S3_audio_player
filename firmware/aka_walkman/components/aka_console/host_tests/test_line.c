// Input bytes to lines: endings, editing, length limit and binary garbage.
#include <string.h>

#include "aka_console_priv.h"
#include "unity.h"

static aka_line_t line;

void setUp(void)
{
    memset(&line, 0, sizeof(line));
}

void tearDown(void) {}

// Feeds all bytes and returns the event of the last one.
static aka_line_event_t feed(const char *bytes)
{
    aka_line_event_t event = AKA_LINE_IGNORED;
    for (const char *byte = bytes; *byte != '\0'; byte++) {
        event = aka_console_line_feed(&line, (uint8_t)*byte);
    }
    return event;
}

static void expect_line(const char *bytes, aka_line_event_t event, const char *text)
{
    TEST_ASSERT_EQUAL_INT(event, feed(bytes));
    TEST_ASSERT_EQUAL_STRING(text, line.text);
    aka_console_line_reset(&line);
}

static void test_lf_cr_and_crlf_each_end_one_line(void)
{
    expect_line("a\n", AKA_LINE_DONE, "a");
    expect_line("b\r", AKA_LINE_DONE, "b");
    TEST_ASSERT_EQUAL_INT(AKA_LINE_IGNORED, feed("\n"));
    expect_line("c\n", AKA_LINE_DONE, "c");
}

static void test_utf8_and_tab_are_text(void)
{
    expect_line("cat\t/M\xc3\xbasica\n", AKA_LINE_DONE, "cat\t/M\xc3\xbasica");
}

static void test_backspace_removes_a_whole_character(void)
{
    expect_line("a\xc3\xba\b\n", AKA_LINE_DONE, "a");
    expect_line("ab\x7f\n", AKA_LINE_DONE, "a");
    expect_line("\bz\n", AKA_LINE_DONE, "z");
}

static void test_256_bytes_fit(void)
{
    for (int i = 0; i < 256; i++) {
        TEST_ASSERT_EQUAL_INT(AKA_LINE_ADDED, feed("x"));
    }
    TEST_ASSERT_EQUAL_INT(AKA_LINE_DONE, feed("\n"));
    TEST_ASSERT_EQUAL_size_t(256, strlen(line.text));
}

static void test_257_bytes_are_too_long(void)
{
    for (int i = 0; i < 256; i++) {
        feed("x");
    }
    TEST_ASSERT_EQUAL_INT(AKA_LINE_IGNORED, feed("x"));
    TEST_ASSERT_EQUAL_INT(AKA_LINE_TOO_LONG, feed("\n"));
    aka_console_line_reset(&line);
    expect_line("ok\n", AKA_LINE_DONE, "ok");
}

static void test_control_bytes_spoil_the_line_until_newline(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_LINE_BAD, feed("\x01\x02\xff\xfe\n"));
    aka_console_line_reset(&line);
    TEST_ASSERT_EQUAL_INT(AKA_LINE_BAD, feed("ver\x1b[Asion\n"));
    aka_console_line_reset(&line);
    expect_line("version\n", AKA_LINE_DONE, "version");
}

static void test_broken_utf8_is_bad(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_LINE_BAD, feed("a\xc3\n"));
    aka_console_line_reset(&line);
    TEST_ASSERT_EQUAL_INT(AKA_LINE_BAD, feed("a\xbf\n"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_lf_cr_and_crlf_each_end_one_line);
    RUN_TEST(test_utf8_and_tab_are_text);
    RUN_TEST(test_backspace_removes_a_whole_character);
    RUN_TEST(test_256_bytes_fit);
    RUN_TEST(test_257_bytes_are_too_long);
    RUN_TEST(test_control_bytes_spoil_the_line_until_newline);
    RUN_TEST(test_broken_utf8_is_bad);
    return UNITY_END();
}
