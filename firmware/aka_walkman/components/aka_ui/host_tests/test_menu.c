// Menu entries and status bar icons as another component registers them.
#include <string.h>

#include "fake_ui.h"
#include "unity.h"

#define ROW(n) ((n) * 8)

static void page_draw(void)
{
    aka_ui_status_bar();
}

static const aka_screen_ops_t PAGE_OPS = {.draw = page_draw};
AKA_SCREEN(later, PAGE_OPS);
AKA_SCREEN(sooner, PAGE_OPS);

AKA_MENU_ITEM("Later", later, 20);
AKA_MENU_ITEM("Sooner", sooner, 10);
AKA_MENU_ITEM("Broken", nowhere, 30);

void setUp(void)
{
    fake_ui_start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("menu"));
    fake_ui_pump();
}

void tearDown(void)
{
    aka_ui_status_set(AKA_ICON_WIFI, false);
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void turn(int steps)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps);
}

static void push_knob(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}

static void test_entries_are_listed_by_order(void)
{
    const aka_menu_item_t *items[AKA_UI_MENU_MAX];

    TEST_ASSERT_EQUAL(3, aka_menu_items(items, AKA_UI_MENU_MAX));
    TEST_ASSERT_EQUAL_STRING("Sooner", items[0]->title);
    TEST_ASSERT_EQUAL_STRING("Later", items[1]->title);
    TEST_ASSERT_EQUAL_STRING("Broken", items[2]->title);
}

// The row of pixels that `title` alone would give, against what is shown.
static void assert_row_reads(int row, const char *title, bool selected)
{
    aka_lcd_fb_t wanted;
    aka_lcd_fb_t shown;
    aka_fb_clear(&wanted);
    aka_fb_text(&wanted, 0, ROW(row), AKA_LCD_FONT_6X8, title);
    if (selected) {
        aka_fb_invert_rect(&wanted, 0, ROW(row), AKA_LCD_WIDTH, 8);
    }
    aka_lcd_snapshot(&shown);
    TEST_ASSERT_EQUAL_MEMORY(&wanted.bytes[row * AKA_LCD_WIDTH], &shown.bytes[row * AKA_LCD_WIDTH],
                             AKA_LCD_WIDTH);
}

static void test_the_menu_shows_order_10_above_order_20(void)
{
    assert_row_reads(1, "Sooner", true);
    assert_row_reads(2, "Later", false);
}

static void test_select_opens_the_entry_and_mx4_returns_to_it(void)
{
    turn(1);
    push_knob();
    TEST_ASSERT_EQUAL_STRING("later", top());

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL_STRING("menu", top());
    assert_row_reads(2, "Later", true);
}

static void test_an_entry_without_its_screen_stays_in_the_menu(void)
{
    turn(5);

    push_knob();

    TEST_ASSERT_EQUAL_STRING("menu", top());
}

static void test_status_icons_appear_and_disappear(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("sooner"));
    fake_ui_pump();
    // The first place after the source icon.
    TEST_ASSERT_EQUAL(0, fake_ui_pixels(10, 0, 18, 8));

    aka_ui_status_set(AKA_ICON_WIFI, true);
    fake_ui_pump();
    aka_lcd_fb_t with;
    aka_lcd_snapshot(&with);
    aka_lcd_clear();
    aka_ui_icon(10, 0, AKA_ICON_WIFI);
    aka_lcd_fb_t icon;
    aka_lcd_snapshot(&icon);
    TEST_ASSERT_EQUAL_MEMORY(&icon.bytes[10], &with.bytes[10], 8);

    aka_ui_status_set(AKA_ICON_WIFI, false);
    fake_ui_pump();
    TEST_ASSERT_EQUAL(0, fake_ui_pixels(10, 0, 18, 8));
}

static void test_every_icon_on_leaves_the_battery_readable(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("sooner"));
    fake_ui_pump();
    const int battery = fake_ui_pixels(59, 0, 84, 8);

    for (int icon = 0; icon < AKA_ICON_COUNT; icon++) {
        aka_ui_status_set((aka_icon_t)icon, true);
    }
    fake_ui_pump();
    TEST_ASSERT_EQUAL(battery, fake_ui_pixels(59, 0, 84, 8));
    for (int icon = 0; icon < AKA_ICON_COUNT; icon++) {
        aka_ui_status_set((aka_icon_t)icon, false);
    }
    aka_ui_status_set(AKA_ICON_COUNT, true); // no such icon
    TEST_ASSERT_EQUAL(0, aka_ui_status_now().icons);
}

static void test_the_source_icon_and_an_unknown_battery(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("sooner"));
    fake_ui_pump();
    aka_lcd_fb_t note;
    aka_lcd_snapshot(&note);

    aka_ui_status_source(AKA_ICON_USB);
    fake_ui.battery_percent = AKA_SOC_UNKNOWN;
    fake_ui_pump();
    aka_lcd_fb_t usb;
    aka_lcd_snapshot(&usb);

    TEST_ASSERT_TRUE(memcmp(&note.bytes[0], &usb.bytes[0], 8) != 0);
    TEST_ASSERT_TRUE(memcmp(&note.bytes[68], &usb.bytes[68], 16) != 0);
    aka_ui_status_source(AKA_ICON_NOTE);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_entries_are_listed_by_order);
    RUN_TEST(test_the_menu_shows_order_10_above_order_20);
    RUN_TEST(test_select_opens_the_entry_and_mx4_returns_to_it);
    RUN_TEST(test_an_entry_without_its_screen_stays_in_the_menu);
    RUN_TEST(test_status_icons_appear_and_disappear);
    RUN_TEST(test_every_icon_on_leaves_the_battery_readable);
    RUN_TEST(test_the_source_icon_and_an_unknown_battery);
    return UNITY_END();
}
