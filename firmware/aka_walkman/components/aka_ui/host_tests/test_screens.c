// The screen stack, key routing, back and menu, drawing only on change.
#include <string.h>

#include "aka_lcd_type.h"
#include "fake_port.h"
#include "fake_ui.h"
#include "host_log.h"
#include "unity.h"

static char calls[256]; // "+name -name " as screens are shown and hidden
static int draws;
static int events;
static bool use_keys;
static uint32_t draw_takes_ms;

static void note(const char *what)
{
    TEST_ASSERT_TRUE(strlen(calls) + strlen(what) < sizeof(calls));
    strcat(calls, what);
}

static bool on_event(const aka_event_key_t *key)
{
    (void)key;
    events++;
    return use_keys;
}

static void draw(void)
{
    draws++;
    fake_ui.now_ms += draw_takes_ms;
    aka_type_bold("Test", 0, 0, AKA_INK_DARK);
}

#define SCREEN(name_)                                                       \
    static void enter_##name_(void) { note("+" #name_ " "); }               \
    static void leave_##name_(void) { note("-" #name_ " "); }               \
    static const aka_screen_ops_t ops_##name_ = {                           \
        .on_enter = enter_##name_, .on_leave = leave_##name_,               \
        .on_event = on_event, .draw = draw};                                \
    AKA_SCREEN(name_, ops_##name_)

SCREEN(a);
SCREEN(b);

void setUp(void)
{
    calls[0] = '\0';
    draws = 0;
    events = 0;
    use_keys = false;
    draw_takes_ms = 0;
    aka_host_log_reset();
    fake_ui_start();
}

void tearDown(void) {}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void go(esp_err_t sent)
{
    TEST_ASSERT_EQUAL(ESP_OK, sent);
    fake_ui_pump();
}

static void click_mx4(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
}

static void test_starts_on_the_home_screen(void)
{
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_TRUE(fake_ui_pixels(0, 0, 84, 48) > 0);
}

static void test_push_pop_and_replace_tell_the_screens(void)
{
    go(aka_ui_push("a"));
    go(aka_ui_push("b"));
    go(aka_ui_pop());
    go(aka_ui_replace("b"));
    go(aka_ui_pop());

    TEST_ASSERT_EQUAL_STRING("+a -a +b -b +a -a +b -b ", calls);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_the_first_screen_is_not_popped(void)
{
    go(aka_ui_pop());

    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_show_goes_back_to_a_screen_in_the_stack(void)
{
    go(aka_ui_show("a"));
    go(aka_ui_show("b"));
    go(aka_ui_show("b"));
    TEST_ASSERT_EQUAL(3, fake_ui.ui.depth);

    go(aka_ui_show("a"));

    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
    TEST_ASSERT_EQUAL_STRING("a", top());
}

static void test_unknown_screen_changes_nothing(void)
{
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_ui_push("nosuch"));
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, aka_ui_show("nosuch"));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, aka_ui_replace(NULL));
    TEST_ASSERT_EQUAL(0, fake_ui.queued);
}

static void test_a_full_stack_keeps_its_top(void)
{
    for (int i = 0; i < AKA_UI_STACK_MAX + 2; i++) {
        go(aka_ui_push(i % 2 == 0 ? "a" : "b"));
    }

    TEST_ASSERT_EQUAL(AKA_UI_STACK_MAX, fake_ui.ui.depth);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "stack full"));
}

static void test_only_the_top_screen_gets_keys(void)
{
    go(aka_ui_push("a"));
    use_keys = true;

    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);

    TEST_ASSERT_EQUAL(1, events);
    TEST_ASSERT_EQUAL_STRING("a", top());
}

static void test_mx4_goes_back_and_from_the_first_screen_opens_the_menu(void)
{
    go(aka_ui_push("a"));
    go(aka_ui_push("b"));

    click_mx4();
    TEST_ASSERT_EQUAL_STRING("a", top());
    click_mx4();
    TEST_ASSERT_EQUAL_STRING("home", top());
    click_mx4();
    TEST_ASSERT_EQUAL_STRING("menu", top());
    click_mx4();
    TEST_ASSERT_EQUAL_STRING("home", top());
}

// What a replaced home screen does: the menu opens from it.
static void test_mx4_opens_the_menu_from_a_screen_that_replaced_home(void)
{
    go(aka_ui_replace("a"));

    click_mx4();
    TEST_ASSERT_EQUAL_STRING("menu", top());
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
    click_mx4();
    TEST_ASSERT_EQUAL_STRING("a", top());
}

static void test_a_held_mx4_is_the_lock_and_does_not_navigate(void)
{
    go(aka_ui_push("a"));

    // Locking: the release is dropped by aka_input.
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL_STRING("a", top());
    // Held on, not locked.
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("a", top());

    click_mx4();
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_a_screen_that_uses_mx4_keeps_the_user(void)
{
    go(aka_ui_push("a"));
    use_keys = true;

    click_mx4();

    TEST_ASSERT_EQUAL_STRING("a", top());
}

static void test_draws_only_when_something_changed(void)
{
    go(aka_ui_push("a"));
    const int drawn = draws;
    const int transfers = fake.transfers;

    fake_ui_advance(10000);
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0); // not used
    TEST_ASSERT_EQUAL(drawn, draws);
    TEST_ASSERT_EQUAL(transfers, fake.transfers);

    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL(drawn + 1, draws);
    // The same picture: nothing is sent to the display.
    TEST_ASSERT_EQUAL(transfers, fake.transfers);

    use_keys = true;
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL(drawn + 2, draws);
}

static void test_a_battery_change_draws_within_a_second(void)
{
    go(aka_ui_push("a"));
    const int drawn = draws;

    fake_ui.battery_percent = 75;
    fake_ui_advance(AKA_UI_BATTERY_POLL_MS);

    TEST_ASSERT_EQUAL(drawn + 1, draws);
}

static void test_slow_draw_is_logged(void)
{
    draw_takes_ms = AKA_UI_SLOW_DRAW_MS;
    go(aka_ui_push("a"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "slow draw"));

    draw_takes_ms = AKA_UI_SLOW_DRAW_MS + 5;
    aka_ui_redraw();
    fake_ui_pump();

    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "ui: slow draw ms=25"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_starts_on_the_home_screen);
    RUN_TEST(test_push_pop_and_replace_tell_the_screens);
    RUN_TEST(test_the_first_screen_is_not_popped);
    RUN_TEST(test_show_goes_back_to_a_screen_in_the_stack);
    RUN_TEST(test_unknown_screen_changes_nothing);
    RUN_TEST(test_a_full_stack_keeps_its_top);
    RUN_TEST(test_only_the_top_screen_gets_keys);
    RUN_TEST(test_mx4_goes_back_and_from_the_first_screen_opens_the_menu);
    RUN_TEST(test_mx4_opens_the_menu_from_a_screen_that_replaced_home);
    RUN_TEST(test_a_held_mx4_is_the_lock_and_does_not_navigate);
    RUN_TEST(test_a_screen_that_uses_mx4_keeps_the_user);
    RUN_TEST(test_draws_only_when_something_changed);
    RUN_TEST(test_a_battery_change_draws_within_a_second);
    RUN_TEST(test_slow_draw_is_logged);
    return UNITY_END();
}
