// Whatever lies beyond the screen is cut off: no write leaves the framebuffer
// and nothing wraps to another row.
#include <limits.h>
#include <string.h>

#include "aka_lcd_priv.h"
#include "unity.h"

#define GUARD_BYTES 256
#define GUARD_VALUE 0xA5

typedef struct {
    uint8_t before[GUARD_BYTES];
    aka_lcd_fb_t fb;
    uint8_t after[GUARD_BYTES];
} guarded_t;

static guarded_t screen;

void setUp(void)
{
    memset(&screen, GUARD_VALUE, sizeof(screen));
    aka_fb_clear(&screen.fb);
}

void tearDown(void)
{
    TEST_ASSERT_EACH_EQUAL_HEX8(GUARD_VALUE, screen.before, GUARD_BYTES);
    TEST_ASSERT_EACH_EQUAL_HEX8(GUARD_VALUE, screen.after, GUARD_BYTES);
}

static int pixels_in(int x0, int y0, int x1, int y1)
{
    int count = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            count += aka_fb_get(&screen.fb, x, y) ? 1 : 0;
        }
    }
    return count;
}

static int all_pixels(void)
{
    return pixels_in(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT);
}

static void test_text_at_the_right_edge_does_not_wrap(void)
{
    aka_fb_text(&screen.fb, 80, 0, AKA_LCD_FONT_6X8, "WWWWWWWW");

    TEST_ASSERT_TRUE(pixels_in(80, 0, 84, 8) > 0);
    TEST_ASSERT_EQUAL(pixels_in(80, 0, 84, 8), all_pixels());
}

static void test_text_beyond_every_edge(void)
{
    aka_fb_text(&screen.fb, -3, -4, AKA_LCD_FONT_6X8, "WW");
    aka_fb_text(&screen.fb, 80, 44, AKA_LCD_FONT_4X6, "WW");
    aka_fb_text(&screen.fb, 84, 0, AKA_LCD_FONT_6X8, "W");
    aka_fb_text(&screen.fb, 0, 48, AKA_LCD_FONT_6X8, "W");
    aka_fb_text(&screen.fb, INT_MIN, 0, AKA_LCD_FONT_6X8, "W");
    aka_fb_text(&screen.fb, INT_MAX, INT_MAX, AKA_LCD_FONT_6X8, "W");
    aka_fb_text(&screen.fb, 0, INT_MIN, AKA_LCD_FONT_6X8, "W");

    TEST_ASSERT_TRUE(pixels_in(0, 0, 12, 4) > 0);
}

static void test_rect_left_of_the_screen(void)
{
    aka_fb_rect(&screen.fb, -5, 10, 10, 6, AKA_LCD_OUTLINE, true);

    // Columns 0..4 remain: top and bottom edges, and the right edge at x = 4.
    TEST_ASSERT_TRUE(aka_fb_get(&screen.fb, 0, 10));
    TEST_ASSERT_TRUE(aka_fb_get(&screen.fb, 4, 12));
    TEST_ASSERT_FALSE(aka_fb_get(&screen.fb, 0, 12));
    TEST_ASSERT_EQUAL(5 + 5 + 4, all_pixels());
}

static void test_huge_rects(void)
{
    aka_fb_rect(&screen.fb, -5, -5, INT_MAX, INT_MAX, AKA_LCD_OUTLINE, true);
    aka_fb_rect(&screen.fb, INT_MAX, INT_MAX, INT_MAX, INT_MAX, AKA_LCD_FILLED, true);
    aka_fb_rect(&screen.fb, INT_MIN, INT_MIN, 10, 10, AKA_LCD_FILLED, true);
    TEST_ASSERT_EQUAL(0, all_pixels());

    aka_fb_rect(&screen.fb, -5, -5, INT_MAX, INT_MAX, AKA_LCD_FILLED, true);
    TEST_ASSERT_EQUAL(AKA_LCD_WIDTH * AKA_LCD_HEIGHT, all_pixels());

    aka_fb_invert_rect(&screen.fb, -100, -100, INT_MAX, INT_MAX);
    TEST_ASSERT_EQUAL(0, all_pixels());
}

static void test_bitmap_beyond_the_bottom(void)
{
    static const uint8_t block[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

    aka_fb_bitmap(&screen.fb, 10, 44, 8, 8, block);
    aka_fb_bitmap(&screen.fb, 80, -4, 8, 8, block);
    aka_fb_bitmap(&screen.fb, 100, 100, 8, 8, block);

    TEST_ASSERT_EQUAL(8 * 4, pixels_in(10, 44, 18, 48));
    TEST_ASSERT_EQUAL(4 * 4, pixels_in(80, 0, 84, 4));
    TEST_ASSERT_EQUAL(8 * 4 + 4 * 4, all_pixels());
}

static void test_pixels_and_lines_outside(void)
{
    aka_fb_pixel(&screen.fb, -1, 0, true);
    aka_fb_pixel(&screen.fb, 84, 0, true);
    aka_fb_pixel(&screen.fb, 0, -1, true);
    aka_fb_pixel(&screen.fb, 0, 48, true);
    TEST_ASSERT_EQUAL(0, all_pixels());

    aka_fb_line(&screen.fb, -10, -10, 100, 100, true);
    TEST_ASSERT_EQUAL(48, all_pixels());
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_text_at_the_right_edge_does_not_wrap);
    RUN_TEST(test_text_beyond_every_edge);
    RUN_TEST(test_rect_left_of_the_screen);
    RUN_TEST(test_huge_rects);
    RUN_TEST(test_bitmap_beyond_the_bottom);
    RUN_TEST(test_pixels_and_lines_outside);
    return UNITY_END();
}
