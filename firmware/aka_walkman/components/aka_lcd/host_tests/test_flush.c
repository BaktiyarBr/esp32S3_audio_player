// The setup of the display, and that a flush sends only the changed rectangle.
#include "aka_lcd_priv.h"
#include "fake_port.h"
#include "unity.h"

void setUp(void)
{
    fake_port_reset();
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_start());
}

void tearDown(void) {}

static size_t flush(void)
{
    size_t sent = 0;
    fake.transfers = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_flush_counted(&sent));
    TEST_ASSERT_EQUAL(sent, fake_port_data_bytes());
    return sent;
}

static void expect_address(int transfer, int bank, int column)
{
    const uint8_t expected[] = {(uint8_t)(0x40 | bank), (uint8_t)(0x80 | column)};
    TEST_ASSERT_FALSE(fake.log[transfer].is_data);
    TEST_ASSERT_EQUAL(sizeof(expected), fake.log[transfer].size);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, fake.log[transfer].bytes, sizeof(expected));
}

static void test_start_sets_up_and_clears_the_display(void)
{
    // Extended set, contrast 60, temperature coefficient 0, bias 1:48, basic
    // set, normal display.
    const uint8_t setup[] = {0x21, 0x80 | 60, 0x04, 0x14, 0x20, 0x0C};

    TEST_ASSERT_FALSE(fake.log[0].is_data);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(setup, fake.log[0].bytes, sizeof(setup));
    TEST_ASSERT_EQUAL(AKA_LCD_FB_BYTES, fake_port_data_bytes());
    for (int i = 1; i < fake.transfers; i++) {
        if (fake.log[i].is_data) {
            TEST_ASSERT_EACH_EQUAL_HEX8(0, fake.log[i].bytes, fake.log[i].size);
        }
    }
    // Half brightness: the pin is high half of the time.
    TEST_ASSERT_EQUAL(AKA_LCD_BL_DUTY_MAX / 2, fake.bl_duty);
}

static void test_an_unchanged_frame_sends_nothing(void)
{
    TEST_ASSERT_EQUAL(0, flush());
    TEST_ASSERT_EQUAL(0, fake.transfers);

    // Drawn again the same: still nothing.
    aka_lcd_text(0, 0, AKA_LCD_FONT_6X8, "same");
    TEST_ASSERT_TRUE(flush() > 0);
    aka_lcd_clear();
    aka_lcd_text(0, 0, AKA_LCD_FONT_6X8, "same");
    TEST_ASSERT_EQUAL(0, flush());
}

static void test_one_pixel_sends_one_byte(void)
{
    aka_lcd_pixel(10, 20, true);

    TEST_ASSERT_EQUAL(1, flush());

    TEST_ASSERT_EQUAL(2, fake.transfers);
    expect_address(0, 2, 10);
    TEST_ASSERT_EQUAL_HEX8(1 << 4, fake.log[1].bytes[0]);
}

static void test_changes_are_sent_as_one_rectangle(void)
{
    aka_lcd_pixel(5, 8, true);
    aka_lcd_pixel(30, 31, true);

    // Banks 1 to 3, columns 5 to 30.
    TEST_ASSERT_EQUAL(3 * 26, flush());

    TEST_ASSERT_EQUAL(6, fake.transfers);
    expect_address(0, 1, 5);
    expect_address(2, 2, 5);
    expect_address(4, 3, 5);
}

static void test_contrast_goes_out_at_once(void)
{
    const uint8_t expected[] = {0x21, 0x80 | 70, 0x20};
    fake.transfers = 0;

    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_set_contrast(70));

    TEST_ASSERT_EQUAL(1, fake.transfers);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, fake.log[0].bytes, sizeof(expected));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_lcd_set_contrast(128));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_lcd_set_contrast(-1));
}

static void test_backlight_pin_is_inverted(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_set_backlight(0));
    TEST_ASSERT_EQUAL(AKA_LCD_BL_DUTY_MAX, fake.bl_duty); // high: off
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_set_backlight(100));
    TEST_ASSERT_EQUAL(0, fake.bl_duty);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_lcd_set_backlight(101));
    TEST_ASSERT_EQUAL(0, fake.bl_duty);
}

static void test_a_failed_flush_is_sent_again_in_full(void)
{
    aka_lcd_pixel(1, 1, true);
    fake.send_result = ESP_FAIL;
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_lcd_flush());

    fake.send_result = ESP_OK;

    TEST_ASSERT_EQUAL(AKA_LCD_FB_BYTES, flush());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_start_sets_up_and_clears_the_display);
    RUN_TEST(test_an_unchanged_frame_sends_nothing);
    RUN_TEST(test_one_pixel_sends_one_byte);
    RUN_TEST(test_changes_are_sent_as_one_rectangle);
    RUN_TEST(test_contrast_goes_out_at_once);
    RUN_TEST(test_backlight_pin_is_inverted);
    RUN_TEST(test_a_failed_flush_is_sent_again_in_full);
    return UNITY_END();
}
