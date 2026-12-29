// Menu entries as another component registers them, the states and the home
// screen that shows one of them.
#include <string.h>

#include "aka_look.h"
#include "fake_ui.h"
#include "unity.h"

static int draws;

static void page_draw(void)
{
    draws++;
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

static void test_a_changed_state_draws_again(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("sooner"));
    fake_ui_pump();
    const int drawn = draws;

    aka_ui_status_set(AKA_ICON_WIFI, true);
    fake_ui_pump();
    aka_ui_status_set(AKA_ICON_WIFI, true); // as it was
    fake_ui_pump();
    TEST_ASSERT_EQUAL(drawn + 1, draws);

    aka_ui_status_source(AKA_ICON_USB);
    fake_ui_pump();
    TEST_ASSERT_EQUAL(drawn + 2, draws);
    TEST_ASSERT_EQUAL(AKA_ICON_USB, aka_ui_status_now().source);
    aka_ui_status_source(AKA_ICON_NOTE);
}

static void test_every_state_on_and_off(void)
{
    for (int icon = 0; icon < AKA_ICON_COUNT; icon++) {
        aka_ui_status_set((aka_icon_t)icon, true);
    }
    TEST_ASSERT_EQUAL((1u << AKA_ICON_COUNT) - 1, aka_ui_status_now().icons);
    for (int icon = 0; icon < AKA_ICON_COUNT; icon++) {
        aka_ui_status_set((aka_icon_t)icon, false);
    }
    aka_ui_status_set(AKA_ICON_COUNT, true); // no such state
    TEST_ASSERT_EQUAL(0, aka_ui_status_now().icons);
}

static void test_the_home_screen_says_that_the_buttons_are_locked(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("home"));
    fake_ui_pump();
    char unlocked[FAKE_DUMP_BYTES];
    char locked[FAKE_DUMP_BYTES];
    fake_ui_dump(unlocked);

    aka_ui_status_set(AKA_ICON_LOCK, true);
    fake_ui_pump();
    fake_ui_dump(locked);
    TEST_ASSERT_TRUE(strcmp(unlocked, locked) != 0);
    aka_lcd_clear();
    aka_look_notice(AKA_LOOK_ICON_INFO, "aka", "Locked");
    fake_ui_dump(unlocked);
    TEST_ASSERT_EQUAL_STRING(unlocked, locked);
    aka_ui_status_set(AKA_ICON_LOCK, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_entries_are_listed_by_order);
    RUN_TEST(test_the_menu_shows_order_10_before_order_20);
    RUN_TEST(test_the_menu_goes_round_at_both_ends);
    RUN_TEST(test_select_opens_the_entry_and_mx4_returns_to_it);
    RUN_TEST(test_an_entry_without_its_screen_stays_in_the_menu);
    RUN_TEST(test_a_changed_state_draws_again);
    RUN_TEST(test_every_state_on_and_off);
    RUN_TEST(test_the_home_screen_says_that_the_buttons_are_locked);
    return UNITY_END();
}
