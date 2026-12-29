// Menu entries and status bar icons as another component registers them.
#include <string.h>

#include "aka_look.h"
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

static int menu_offset; // of the selection from the first entry

void setUp(void)
{
    fake_ui_start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("menu"));
    fake_ui_pump();
}

void tearDown(void)
{
    // Back to the first entry, which the screen would otherwise keep.
    while (menu_offset % 3 != 0) {
        menu_offset++;
        TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("menu"));
        fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    }
    aka_ui_status_set(AKA_ICON_WIFI, false);
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void turn(int steps)
{
    menu_offset += (steps % 3 + 3) % 3;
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

// Under the strip of icons the menu names the chosen entry, in the middle.
static void assert_menu_names(const char *title)
{
    aka_lcd_fb_t shown;
    aka_lcd_fb_t wanted;
    aka_lcd_snapshot(&shown);
    aka_lcd_clear();
    aka_type_bold(title, 2 + (80 - aka_type_bold_width(title) + 1) / 2, 38, AKA_INK_DARK);
    aka_lcd_snapshot(&wanted);
    for (int y = 34; y < AKA_LCD_HEIGHT; y++) {
        for (int x = 0; x < AKA_LCD_WIDTH; x++) {
            TEST_ASSERT_EQUAL_MESSAGE(aka_fb_get(&wanted, x, y), aka_fb_get(&shown, x, y), title);
        }
    }
}

static void settle(void)
{
    fake_ui_advance(800); // the icons have slid to their places
}

static void test_the_menu_shows_order_10_before_order_20(void)
{
    assert_menu_names("Sooner");
    aka_ui_redraw();
    fake_ui_pump();
    turn(1);
    settle();
    assert_menu_names("Later");
}

static void test_the_menu_goes_round_at_both_ends(void)
{
    turn(-1);
    settle();
    assert_menu_names("Broken");
    turn(1);
    settle();
    assert_menu_names("Sooner");
    turn(7); // twice round and one more
    settle();
    assert_menu_names("Later");
    turn(-7);
}

static void test_select_opens_the_entry_and_mx4_returns_to_it(void)
{
    turn(1);
    push_knob();
    TEST_ASSERT_EQUAL_STRING("later", top());

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL_STRING("menu", top());
    assert_menu_names("Later");
}

static void test_an_entry_without_its_screen_stays_in_the_menu(void)
{
    turn(-1);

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
    RUN_TEST(test_the_menu_shows_order_10_before_order_20);
    RUN_TEST(test_the_menu_goes_round_at_both_ends);
    RUN_TEST(test_select_opens_the_entry_and_mx4_returns_to_it);
    RUN_TEST(test_an_entry_without_its_screen_stays_in_the_menu);
    RUN_TEST(test_status_icons_appear_and_disappear);
    RUN_TEST(test_every_icon_on_leaves_the_battery_readable);
    RUN_TEST(test_the_source_icon_and_an_unknown_battery);
    return UNITY_END();
}
