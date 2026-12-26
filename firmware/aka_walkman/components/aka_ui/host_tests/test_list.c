// The list widget, the empty one included.
#include "fake_ui.h"
#include "unity.h"

static const char *const ITEMS[] = {"one", "two",   "three", "four",
                                    "five", "six", "a name too long for one row"};
#define COUNT 7
#define ROWS 3
#define LIST_Y 16

static aka_list_t list;
static int events_used;

static bool on_event(const aka_event_key_t *key)
{
    const int steps = aka_list_steps(key);
    if (steps == 0 || list.count == 0) {
        return false;
    }
    list = aka_list_scroll(list, steps);
    events_used++;
    return true;
}

static void draw(void)
{
    aka_list_draw(list, LIST_Y);
}

static const aka_screen_ops_t OPS = {.on_event = on_event, .draw = draw};
AKA_SCREEN(list_test, OPS);

void setUp(void)
{
    fake_ui_start();
    events_used = 0;
    list = aka_list_init(ITEMS, COUNT, ROWS, AKA_LCD_FONT_6X8);
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("list_test"));
    fake_ui_pump();
}

void tearDown(void) {}

// The corner right of every short name: on only in the inverted row.
static int inverted_row(void)
{
    int found = -1;
    for (int row = 0; row < ROWS; row++) {
        const int top = LIST_Y + row * 8;
        if (fake_ui_pixels(80, top, 82, top + 8) == 16) {
            TEST_ASSERT_EQUAL(-1, found);
            found = row;
        }
    }
    return found;
}

static int thumb_top(void)
{
    for (int y = LIST_Y; y < LIST_Y + ROWS * 8; y++) {
        if (fake_ui_pixels(83, y, 84, y + 1) > 0) {
            return y - LIST_Y;
        }
    }
    return -1;
}

static void turn(int steps)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps);
}

static void test_knob_moves_the_selection_and_the_thumb(void)
{
    TEST_ASSERT_EQUAL(0, inverted_row());
    const int top = thumb_top();
    TEST_ASSERT_EQUAL(0, top);

    turn(1);
    const int second = thumb_top();
    turn(1);

    TEST_ASSERT_EQUAL(2, aka_list_selected(list));
    TEST_ASSERT_EQUAL(2, inverted_row());
    TEST_ASSERT_TRUE(second > top);
    TEST_ASSERT_TRUE(thumb_top() > second);
}

static void test_selection_stops_at_both_ends(void)
{
    turn(-1);
    TEST_ASSERT_EQUAL(0, aka_list_selected(list));

    turn(100);
    TEST_ASSERT_EQUAL(COUNT - 1, aka_list_selected(list));
    TEST_ASSERT_EQUAL(COUNT - ROWS, list.first);
    TEST_ASSERT_EQUAL(ROWS * 8, thumb_top() + fake_ui_pixels(83, LIST_Y, 84, 48));
    turn(1);
    TEST_ASSERT_EQUAL(COUNT - 1, aka_list_selected(list));

    turn(INT16_MIN);
    TEST_ASSERT_EQUAL(0, aka_list_selected(list));
    TEST_ASSERT_EQUAL(0, list.first);
}

static void test_window_follows_the_selection(void)
{
    turn(3);
    TEST_ASSERT_EQUAL(1, list.first);
    TEST_ASSERT_EQUAL(2, inverted_row());
    turn(-1);
    TEST_ASSERT_EQUAL(1, list.first);
    TEST_ASSERT_EQUAL(1, inverted_row());
    turn(-2);
    TEST_ASSERT_EQUAL(0, list.first);
    TEST_ASSERT_EQUAL(0, inverted_row());
}

static void test_mx2_and_mx3_scroll_when_pressed_or_held(void)
{
    fake_ui_key(AKA_KEY_MX3, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX3, AKA_KEY_REPEAT, 0);
    fake_ui_key(AKA_KEY_MX3, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL(2, aka_list_selected(list));

    fake_ui_key(AKA_KEY_MX2, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX2, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL(1, aka_list_selected(list));
}

static void test_items_that_fit_have_no_scrollbar(void)
{
    list = aka_list_init(ITEMS, ROWS, ROWS, AKA_LCD_FONT_6X8);
    aka_ui_redraw();
    fake_ui_pump();

    TEST_ASSERT_EQUAL(8, fake_ui_pixels(83, LIST_Y, 84, 48)); // the selected row
}

static void test_dense_font_fits_more_rows(void)
{
    // Five rows of 6 pixels; the fifth item is on the last one.
    list = aka_list_init(ITEMS, COUNT, 5, AKA_LCD_FONT_4X6);
    aka_ui_redraw();
    fake_ui_pump();
    turn(4);

    TEST_ASSERT_EQUAL(6, fake_ui_pixels(80, LIST_Y + 24, 81, LIST_Y + 30));
    TEST_ASSERT_EQUAL(0, fake_ui_pixels(80, LIST_Y + 18, 81, LIST_Y + 24));
}

static void test_empty_list_ignores_every_key(void)
{
    list = aka_list_init(NULL, 0, ROWS, AKA_LCD_FONT_6X8);
    aka_ui_redraw();
    fake_ui_pump();

    turn(1);
    turn(-4);
    fake_ui_key(AKA_KEY_MX2, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX3, AKA_KEY_REPEAT, 0);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);

    TEST_ASSERT_EQUAL(0, events_used);
    TEST_ASSERT_EQUAL(-1, aka_list_selected(list));
    TEST_ASSERT_EQUAL(-1, aka_list_selected(aka_list_scroll(list, 5)));
    TEST_ASSERT_EQUAL(0, fake_ui_pixels(0, 0, 84, 48));
}

static void test_bad_list_arguments_give_an_empty_or_one_row_list(void)
{
    TEST_ASSERT_EQUAL(0, aka_list_init(NULL, 3, ROWS, AKA_LCD_FONT_6X8).count);
    TEST_ASSERT_EQUAL(0, aka_list_init(ITEMS, -1, ROWS, AKA_LCD_FONT_6X8).count);
    TEST_ASSERT_EQUAL(1, aka_list_init(ITEMS, COUNT, 0, AKA_LCD_FONT_6X8).rows);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_knob_moves_the_selection_and_the_thumb);
    RUN_TEST(test_selection_stops_at_both_ends);
    RUN_TEST(test_window_follows_the_selection);
    RUN_TEST(test_mx2_and_mx3_scroll_when_pressed_or_held);
    RUN_TEST(test_items_that_fit_have_no_scrollbar);
    RUN_TEST(test_dense_font_fits_more_rows);
    RUN_TEST(test_empty_list_ignores_every_key);
    RUN_TEST(test_bad_list_arguments_give_an_empty_or_one_row_list);
    return UNITY_END();
}
