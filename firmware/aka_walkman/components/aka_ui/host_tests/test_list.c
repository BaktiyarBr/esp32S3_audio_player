// The list's selection, the empty one included.
#include "aka_ui_priv.h"
#include "unity.h"

static const char *const ITEMS[] = {"one", "two", "three", "four", "five", "six", "seven"};
#define COUNT 7
#define ROWS 3

static aka_list_t list;

void setUp(void)
{
    list = aka_list_init(ITEMS, COUNT, ROWS, AKA_LCD_FONT_6X8);
}

void tearDown(void) {}

static void turn(int steps)
{
    list = aka_list_scroll(list, steps);
}

static int steps_of(aka_key_id_t key, aka_key_action_t action, int value)
{
    const aka_event_key_t event = {.key = key, .action = action, .value = (int16_t)value};
    return aka_list_steps(&event);
}

static void test_selection_stops_at_both_ends(void)
{
    turn(-1);
    TEST_ASSERT_EQUAL(0, aka_list_selected(list));

    turn(100);
    TEST_ASSERT_EQUAL(COUNT - 1, aka_list_selected(list));
    TEST_ASSERT_EQUAL(COUNT - ROWS, list.first);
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
    turn(-1);
    TEST_ASSERT_EQUAL(1, list.first);
    turn(-2);
    TEST_ASSERT_EQUAL(0, list.first);
}

static void test_the_knob_and_mx2_and_mx3_step(void)
{
    TEST_ASSERT_EQUAL(-4, steps_of(AKA_KEY_ENC, AKA_KEY_ROTATE, -4));
    TEST_ASSERT_EQUAL(0, steps_of(AKA_KEY_ENC, AKA_KEY_PUSH, 0));
    TEST_ASSERT_EQUAL(1, steps_of(AKA_KEY_MX3, AKA_KEY_PRESS, 0));
    TEST_ASSERT_EQUAL(1, steps_of(AKA_KEY_MX3, AKA_KEY_REPEAT, 0));
    TEST_ASSERT_EQUAL(0, steps_of(AKA_KEY_MX3, AKA_KEY_RELEASE, 0));
    TEST_ASSERT_EQUAL(-1, steps_of(AKA_KEY_MX2, AKA_KEY_PRESS, 0));
    TEST_ASSERT_EQUAL(0, steps_of(AKA_KEY_MX2, AKA_KEY_LONG, 0));
    TEST_ASSERT_EQUAL(0, steps_of(AKA_KEY_MX1, AKA_KEY_PRESS, 0));
}

static void test_an_empty_list_has_no_selection(void)
{
    list = aka_list_init(NULL, 0, ROWS, AKA_LCD_FONT_6X8);

    turn(1);
    turn(-4);

    TEST_ASSERT_EQUAL(-1, aka_list_selected(list));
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
    RUN_TEST(test_selection_stops_at_both_ends);
    RUN_TEST(test_window_follows_the_selection);
    RUN_TEST(test_the_knob_and_mx2_and_mx3_step);
    RUN_TEST(test_an_empty_list_has_no_selection);
    RUN_TEST(test_bad_list_arguments_give_an_empty_or_one_row_list);
    return UNITY_END();
}
