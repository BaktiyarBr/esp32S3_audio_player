// The icon set against tests/golden/icons.txt: the 13 icons in two rows, and the
// battery levels below them.
#include <stdio.h>
#include <string.h>

#include "fake_ui.h"
#include "unity.h"

#define PITCH 12
#define PER_ROW 7

void setUp(void)
{
    fake_ui_start();
    aka_lcd_clear();
}

void tearDown(void) {}

static void draw_all(void)
{
    for (int icon = 0; icon < AKA_ICON_COUNT; icon++) {
        aka_ui_icon(icon % PER_ROW * PITCH, icon / PER_ROW * PITCH, (aka_icon_t)icon);
    }
    static const int levels[] = {0, 25, 50, 75, 100};
    for (int i = 0; i < 5; i++) {
        aka_ui_icon_battery(i * PITCH, 2 * PITCH, levels[i], false);
        aka_ui_icon_battery(i * PITCH, 3 * PITCH, levels[i], true);
    }
}

static void test_all_icons_match_the_golden(void)
{
    TEST_ASSERT_EQUAL(13, AKA_ICON_COUNT);
    draw_all();

    fake_ui_assert_golden("icons.txt");
}

static void test_every_icon_is_different_and_not_blank(void)
{
    char seen[AKA_ICON_COUNT][8 * 8 + 1];
    for (int icon = 0; icon < AKA_ICON_COUNT; icon++) {
        aka_lcd_clear();
        aka_ui_icon(0, 0, (aka_icon_t)icon);
        aka_lcd_fb_t fb;
        aka_lcd_snapshot(&fb);
        for (int i = 0; i < 64; i++) {
            seen[icon][i] = aka_fb_get(&fb, i % 8, i / 8) ? '#' : '.';
        }
        seen[icon][64] = '\0';
        TEST_ASSERT_TRUE(fake_ui_pixels(0, 0, 8, 8) > 0);
        TEST_ASSERT_EQUAL(fake_ui_pixels(0, 0, 8, 8), fake_ui_pixels(0, 0, 84, 48));
        for (int other = 0; other < icon; other++) {
            TEST_ASSERT_TRUE(strcmp(seen[icon], seen[other]) != 0);
        }
    }
}

static int battery_pixels(int percent)
{
    aka_lcd_clear();
    aka_ui_icon_battery(0, 0, percent, false);
    return fake_ui_pixels(0, 0, 8, 8);
}

static void test_battery_fills_with_the_charge(void)
{
    const int empty = battery_pixels(0);

    TEST_ASSERT_TRUE(battery_pixels(1) > empty);
    TEST_ASSERT_TRUE(battery_pixels(50) > battery_pixels(25));
    TEST_ASSERT_TRUE(battery_pixels(100) > battery_pixels(75));
    TEST_ASSERT_EQUAL(battery_pixels(100), battery_pixels(1000));
    TEST_ASSERT_EQUAL(empty, battery_pixels(AKA_SOC_UNKNOWN));
}

static void test_unknown_icon_draws_nothing(void)
{
    aka_ui_icon(0, 0, AKA_ICON_COUNT);
    aka_ui_icon(0, 0, (aka_icon_t)-1);

    TEST_ASSERT_EQUAL(0, fake_ui_pixels(0, 0, 84, 48));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_all_icons_match_the_golden);
    RUN_TEST(test_every_icon_is_different_and_not_blank);
    RUN_TEST(test_battery_fills_with_the_charge);
    RUN_TEST(test_unknown_icon_draws_nothing);
    return UNITY_END();
}
