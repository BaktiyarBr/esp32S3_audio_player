// The `lcd` console command.
#include <stdio.h>
#include <string.h>

#include "aka_console_priv.h"
#include "aka_lcd_priv.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define BEGIN "lcd: dump begin\r\n"
#define END "lcd: dump end\r\n"
#define ROW_BYTES (AKA_LCD_WIDTH + 1)

void setUp(void)
{
    fake_port_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_start());
    fake_port_reset();
    aka_host_log_reset();
}

void tearDown(void) {}

static void run(const char *line)
{
    aka_console_execute(line);
}

// The rows of the last dump, after checking its frame.
static const char *dump(void)
{
    fake.console_size = 0;
    run("lcd dump");
    TEST_ASSERT_EQUAL(strlen(BEGIN) + AKA_LCD_HEIGHT * ROW_BYTES + strlen(END), fake.console_size);
    TEST_ASSERT_EQUAL_STRING_LEN(BEGIN, fake.console, strlen(BEGIN));
    TEST_ASSERT_EQUAL_STRING(END, fake.console + fake.console_size - strlen(END));
    return fake.console + strlen(BEGIN);
}

static int pixels(const char *rows, int x0, int y0, int x1, int y1)
{
    int count = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            count += rows[y * ROW_BYTES + x] == '#' ? 1 : 0;
        }
    }
    return count;
}

static void test_dump_is_48_lines_of_84_characters(void)
{
    const char *rows = dump();

    for (int y = 0; y < AKA_LCD_HEIGHT; y++) {
        TEST_ASSERT_EQUAL(AKA_LCD_WIDTH, strspn(rows + y * ROW_BYTES, "#."));
        TEST_ASSERT_EQUAL('\n', rows[y * ROW_BYTES + AKA_LCD_WIDTH]);
    }
}

static void test_text_lands_in_its_cells(void)
{
    run("lcd text 0 0 HELLO");

    const char *rows = dump();

    const int in_text = pixels(rows, 0, 0, 30, 8);
    TEST_ASSERT_TRUE(in_text > 0);
    TEST_ASSERT_EQUAL(in_text, pixels(rows, 0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT));

    run("lcd clear");
    run("lcd text 13 5 \"a b\"");
    rows = dump();
    TEST_ASSERT_TRUE(pixels(rows, 78, 40, 84, 48) > 0);
    TEST_ASSERT_EQUAL(pixels(rows, 78, 40, 84, 48), pixels(rows, 0, 0, 84, 48));
}

static void test_flush_logs_bytes_and_time(void)
{
    run("lcd test");
    run("lcd flush");
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "lcd: flush bytes="));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "lcd: flush bytes=0 "));
    aka_host_log_reset();

    run("lcd flush");

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "lcd: flush bytes=0 ms=0"));
}

static void test_backlight_and_contrast(void)
{
    run("lcd bl 0");
    TEST_ASSERT_EQUAL(AKA_LCD_BL_DUTY_MAX, fake.bl_duty);
    run("lcd bl 100");
    TEST_ASSERT_EQUAL(0, fake.bl_duty);
    run("lcd contrast 40");
    TEST_ASSERT_EQUAL_HEX8(0x80 | 40, fake.log[0].bytes[1]);
}

static void test_bad_arguments_change_nothing(void)
{
    const char *lines[] = {
        "lcd",
        "lcd nosuch",
        "lcd clear now",
        "lcd bl",
        "lcd bl 101",
        "lcd bl -1",
        "lcd bl ten",
        "lcd bl 5x",
        "lcd bl \"\"",
        "lcd contrast 128",
        "lcd contrast 99999999999999999999",
        "lcd text 14 0 x",
        "lcd text 0 6 x",
        "lcd text 0 0",
        "lcd text 0 0 two words",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        run(lines[i]);
    }
    const char *rows = dump();

    TEST_ASSERT_EQUAL(0, pixels(rows, 0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT));
    TEST_ASSERT_EQUAL(0, fake.transfers);
    TEST_ASSERT_EQUAL(0, fake.bl_duty);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_dump_is_48_lines_of_84_characters);
    RUN_TEST(test_text_lands_in_its_cells);
    RUN_TEST(test_flush_logs_bytes_and_time);
    RUN_TEST(test_backlight_and_contrast);
    RUN_TEST(test_bad_arguments_change_nothing);
    return UNITY_END();
}
