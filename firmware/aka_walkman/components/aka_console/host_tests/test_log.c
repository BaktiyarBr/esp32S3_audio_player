// Log output leaves the console only as whole lines.
#include <string.h>

#include "aka_console_priv.h"
#include "unity.h"

static aka_log_buffer_t buffer;
static char emitted[4096];
static int emits;

static void emit(const char *data, size_t size)
{
    size_t used = strlen(emitted);
    memcpy(emitted + used, data, size);
    emitted[used + size] = '\0';
    emits++;
}

static const int main_task, wifi_task; // two writers
static const void *writer;

static __attribute__((format(printf, 1, 2))) int append(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int length = aka_console_log_append(&buffer, writer, emit, format, args);
    va_end(args);
    return length;
}

void setUp(void)
{
    memset(&buffer, 0, sizeof(buffer));
    emitted[0] = '\0';
    emits = 0;
    writer = &main_task;
}

void tearDown(void) {}

static void test_a_whole_line_is_emitted_at_once(void)
{
    TEST_ASSERT_EQUAL_INT(7, append("I x: %d\n", 1));

    TEST_ASSERT_EQUAL_STRING("I x: 1\n", emitted);
    TEST_ASSERT_EQUAL_INT(1, emits);
}

static void test_pieces_are_joined_until_the_newline(void)
{
    append("I wifi:");
    append("state %d", 2);
    TEST_ASSERT_EQUAL_INT(0, emits);
    append("\n");

    TEST_ASSERT_EQUAL_STRING("I wifi:state 2\n", emitted);
    TEST_ASSERT_EQUAL_INT(1, emits);
}

static void test_another_writer_never_joins_an_unfinished_line(void)
{
    writer = &wifi_task;
    append("I wifi:");
    writer = &main_task;
    append("I main: up\n");
    writer = &wifi_task;
    append("connected\n");

    TEST_ASSERT_EQUAL_STRING("I wifi:\nI main: up\nconnected\n", emitted);
}

static void test_a_line_longer_than_the_buffer_is_emitted_intact(void)
{
    static char text[1000];
    memset(text, 'y', sizeof(text) - 1);

    TEST_ASSERT_EQUAL_INT(1000, append("%s\n", text));

    TEST_ASSERT_EQUAL_size_t(1000, strlen(emitted));
    TEST_ASSERT_EQUAL_INT(1, emits);
}

static void test_a_full_buffer_is_emitted_before_the_next_piece(void)
{
    static char text[400];
    memset(text, 'z', sizeof(text) - 1);

    append("%s", text);
    append("%s\n", text);

    TEST_ASSERT_EQUAL_size_t(399 + 400, strlen(emitted));
    TEST_ASSERT_EQUAL_INT(2, emits);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_whole_line_is_emitted_at_once);
    RUN_TEST(test_pieces_are_joined_until_the_newline);
    RUN_TEST(test_another_writer_never_joins_an_unfinished_line);
    RUN_TEST(test_a_line_longer_than_the_buffer_is_emitted_intact);
    RUN_TEST(test_a_full_buffer_is_emitted_before_the_next_piece);
    return UNITY_END();
}
