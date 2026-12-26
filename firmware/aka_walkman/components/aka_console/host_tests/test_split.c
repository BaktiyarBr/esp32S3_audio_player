// aka_console_split(): quoting, empty lines and the argument and length limits.
#include <string.h>

#include "aka_console.h"
#include "unity.h"

static aka_console_args_t args;

void setUp(void)
{
    memset(&args, 0, sizeof(args));
}

void tearDown(void) {}

static void expect_args(const char *line, int argc, const char *const *expected)
{
    TEST_ASSERT_EQUAL_INT(AKA_CONSOLE_SPLIT_OK, aka_console_split(line, &args));
    TEST_ASSERT_EQUAL_INT(argc, args.argc);
    for (int i = 0; i < argc; i++) {
        TEST_ASSERT_EQUAL_STRING(expected[i], args.argv[i]);
    }
    TEST_ASSERT_NULL(args.argv[argc]);
}

static void test_splits_at_spaces_and_tabs(void)
{
    expect_args("  dac\tvol   -30  ", 3, (const char *[]){"dac", "vol", "-30"});
}

static void test_quoted_argument_is_one_argument(void)
{
    expect_args("cat \"/sdcard/a b.txt\"", 2, (const char *[]){"cat", "/sdcard/a b.txt"});
}

static void test_quotes_inside_a_word_join_it(void)
{
    expect_args("x a\"b c\"d", 2, (const char *[]){"x", "ab cd"});
}

static void test_empty_quotes_are_an_empty_argument(void)
{
    expect_args("x \"\" y", 3, (const char *[]){"x", "", "y"});
}

static void test_apostrophe_is_an_ordinary_character(void)
{
    expect_args("ls N'Roses", 2, (const char *[]){"ls", "N'Roses"});
}

static void test_empty_line_has_no_arguments(void)
{
    expect_args("", 0, NULL);
    expect_args(" \t ", 0, NULL);
}

static void test_unterminated_quote_is_rejected(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_CONSOLE_SPLIT_UNTERMINATED_QUOTE,
                          aka_console_split("cat \"/a b", &args));
    TEST_ASSERT_EQUAL_INT(0, args.argc);
}

static void test_eight_arguments_are_accepted(void)
{
    expect_args("1 2 3 4 5 6 7 8", 8,
                (const char *[]){"1", "2", "3", "4", "5", "6", "7", "8"});
}

static void test_nine_arguments_are_rejected(void)
{
    TEST_ASSERT_EQUAL_INT(AKA_CONSOLE_SPLIT_TOO_MANY_ARGS,
                          aka_console_split("1 2 3 4 5 6 7 8 9", &args));
    TEST_ASSERT_EQUAL_INT(0, args.argc);
}

static void test_256_characters_are_accepted(void)
{
    char line[257];
    memset(line, 'x', 256);
    line[256] = '\0';

    expect_args(line, 1, (const char *[]){line});
}

static void test_257_characters_are_rejected(void)
{
    char line[258];
    memset(line, 'x', 257);
    line[257] = '\0';

    TEST_ASSERT_EQUAL_INT(AKA_CONSOLE_SPLIT_TOO_LONG, aka_console_split(line, &args));
    TEST_ASSERT_EQUAL_INT(0, args.argc);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_splits_at_spaces_and_tabs);
    RUN_TEST(test_quoted_argument_is_one_argument);
    RUN_TEST(test_quotes_inside_a_word_join_it);
    RUN_TEST(test_empty_quotes_are_an_empty_argument);
    RUN_TEST(test_apostrophe_is_an_ordinary_character);
    RUN_TEST(test_empty_line_has_no_arguments);
    RUN_TEST(test_unterminated_quote_is_rejected);
    RUN_TEST(test_eight_arguments_are_accepted);
    RUN_TEST(test_nine_arguments_are_rejected);
    RUN_TEST(test_256_characters_are_accepted);
    RUN_TEST(test_257_characters_are_rejected);
    return UNITY_END();
}
