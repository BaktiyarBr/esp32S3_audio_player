// Command registry and the one result line every command ends with.
#include <string.h>

#include "test_execute/capture.h"
#include "unity.h"

static esp_err_t cmd_say(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        printf("say: %s\n", argv[i]);
    }
    return ESP_OK;
}

static esp_err_t cmd_broken(int argc, char **argv)
{
    (void)argv;
    return argc > 1 ? aka_console_fail("code %d", 7) : ESP_ERR_TIMEOUT;
}

AKA_CONSOLE_CMD(say, "print the arguments", cmd_say);
AKA_CONSOLE_CMD(broken, "always fails", cmd_broken);

void setUp(void) {}
void tearDown(void) {}

static void test_commands_are_sorted_by_name(void)
{
    const aka_console_cmd_t *first = aka_console_commands();

    TEST_ASSERT_EQUAL_STRING("broken", first->name);
    TEST_ASSERT_EQUAL_STRING("say", first->next->name);
    TEST_ASSERT_NULL(first->next->next);
}

static void test_output_is_followed_by_ok(void)
{
    TEST_ASSERT_EQUAL_STRING("say: a b\nsay: c\nOK\n", run_line("say \"a b\" c"));
}

static void test_failure_prints_its_reason(void)
{
    TEST_ASSERT_EQUAL_STRING("ERR code 7\n", run_line("broken now"));
}

static void test_failure_without_reason_prints_the_error_name(void)
{
    run_line("broken now");

    TEST_ASSERT_EQUAL_STRING("ERR ESP_ERR_TIMEOUT\n", run_line("broken"));
}

static void test_unknown_command(void)
{
    TEST_ASSERT_EQUAL_STRING("ERR unknown command\n", run_line("nosuchcmd 1"));
}

static void test_empty_line_prints_nothing(void)
{
    TEST_ASSERT_EQUAL_STRING("", run_line(""));
    TEST_ASSERT_EQUAL_STRING("", run_line("   "));
}

static void test_split_errors_are_results(void)
{
    TEST_ASSERT_EQUAL_STRING("ERR too many arguments\n", run_line("say 2 3 4 5 6 7 8 9"));
    TEST_ASSERT_EQUAL_STRING("ERR unterminated quote\n", run_line("say \"a"));

    char line[300];
    memset(line, 'x', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    TEST_ASSERT_EQUAL_STRING("ERR line too long\n", run_line(line));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_commands_are_sorted_by_name);
    RUN_TEST(test_output_is_followed_by_ok);
    RUN_TEST(test_failure_prints_its_reason);
    RUN_TEST(test_failure_without_reason_prints_the_error_name);
    RUN_TEST(test_unknown_command);
    RUN_TEST(test_empty_line_prints_nothing);
    RUN_TEST(test_split_errors_are_results);
    return UNITY_END();
}
