// A failing SPI is logged at most once a second.
#include <string.h>

#include "aka_lcd_priv.h"
#include "fake_port.h"
#include "host_log.h"
#include "unity.h"

#define LINE "lcd: spi error"

void setUp(void) {}
void tearDown(void) {}

static int logged_lines(void)
{
    int count = 0;
    for (const char *at = strstr(aka_host_log_text(), LINE); at != NULL;
         at = strstr(at + 1, LINE)) {
        count++;
    }
    return count;
}

static void fail_a_flush(int64_t at_us)
{
    fake.now_us = at_us;
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, aka_lcd_flush());
}

static void test_one_line_per_second(void)
{
    fake_port_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_start());
    aka_lcd_pixel(0, 0, true);
    fake.send_result = ESP_ERR_TIMEOUT;
    aka_host_log_reset();

    for (int i = 0; i < 5; i++) {
        fail_a_flush(100 + i * 200000); // five errors within 1 s
    }
    TEST_ASSERT_EQUAL(1, logged_lines());

    fail_a_flush(1000099); // still within a second of the line
    TEST_ASSERT_EQUAL(1, logged_lines());
    fail_a_flush(1000100);
    TEST_ASSERT_EQUAL(2, logged_lines());
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, aka_lcd_set_contrast(50)); // same limit
    TEST_ASSERT_EQUAL(2, logged_lines());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_one_line_per_second);
    return UNITY_END();
}
