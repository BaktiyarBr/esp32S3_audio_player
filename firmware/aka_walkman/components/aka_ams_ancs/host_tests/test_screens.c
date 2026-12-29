// The notice and the menu entry "Phone" on the real UI and display driver.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_phone_alert.h"
#include "aka_phone_priv.h"
#include "aka_ui.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static bool enabled;
static int shown;    // calls of aka_phone_show()
static int timers;   // the notice's time was started
static unsigned last_ms;

bool aka_phone_enabled(void)
{
    return enabled;
}

esp_err_t aka_phone_show(void)
{
    shown++;
    return ESP_OK;
}

void aka_phone_alert_port_lock(void) {}
void aka_phone_alert_port_unlock(void) {}
void *aka_phone_alert_port_alloc(size_t size)
{
    return calloc(1, size);
}

void aka_phone_alert_port_start(unsigned ms)
{
    timers++;
    last_ms = ms;
}

static void now_draw(void) {}
static const aka_screen_ops_t NOW_OPS = {.draw = now_draw};
AKA_SCREEN(now, NOW_OPS);

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void notice(const char *heading)
{
    aka_phone_alert_show("Phone", heading, "", false);
    fake_ui_pump();
}

static void call(void)
{
    aka_phone_alert_show("Phone", "call from Ann", "", true);
    fake_ui_pump();
}

static void time_up(void)
{
    aka_phone_alert_expired();
    fake_ui_pump();
}

void setUp(void)
{
    enabled = true;
    shown = timers = 0;
    fake_ui_start();
    aka_look_set(AKA_LOOK_CASSETTE);
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_replace("now"));
    fake_ui_pump();
}

void tearDown(void)
{
    time_up(); // the screen's own state starts clean for the next test
    time_up(); // and what followed it
}

static void test_a_notice_shows_for_five_seconds(void)
{
    notice("call from Ann");
    TEST_ASSERT_EQUAL_STRING("phone_alert", top());
    TEST_ASSERT_EQUAL_UINT(5000, last_ms);
    TEST_ASSERT_EQUAL_STRING("Phone", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("call from Ann", look_spy.text);
    time_up();
    TEST_ASSERT_EQUAL_STRING("now", top());
}

static void test_a_newer_notice_takes_its_place(void)
{
    notice("call from Ann");
    const int depth = fake_ui.ui.depth;
    notice("Bob");
    TEST_ASSERT_EQUAL(depth, fake_ui.ui.depth);
    TEST_ASSERT_EQUAL(2, timers);
}

static void test_two_at_once_make_one_screen(void)
{
    aka_phone_alert_show("A", "one", "", false);
    aka_phone_alert_show("A", "two", "", false);
    fake_ui_pump();
    TEST_ASSERT_EQUAL(2, fake_ui.ui.depth);
}

static void test_a_call_keeps_its_time_and_a_message_follows(void)
{
    static char ringing[FAKE_DUMP_BYTES], after[FAKE_DUMP_BYTES];
    call();
    fake_ui_dump(ringing);
    notice("Bob");
    TEST_ASSERT_EQUAL(1, timers); // not started again
    fake_ui_dump(after);
    TEST_ASSERT_EQUAL_STRING(ringing, after);
    time_up();
    TEST_ASSERT_EQUAL_STRING("phone_alert", top());
    TEST_ASSERT_EQUAL(2, timers);
    fake_ui_dump(after);
    TEST_ASSERT_TRUE(strcmp(ringing, after) != 0);
    time_up();
    TEST_ASSERT_EQUAL_STRING("now", top());
}

static void test_a_call_takes_the_place_of_a_message(void)
{
    notice("Bob");
    call();
    TEST_ASSERT_EQUAL(2, timers);
}

static void test_long_text_scrolls(void)
{
    static char body[AKA_PHONE_ALERT_BODY_BYTES * 2];
    memset(body, 'w', sizeof(body) - 1);
    aka_phone_alert_show("A very long application name", "title", body, false);
    fake_ui_pump();
    static char first[FAKE_DUMP_BYTES], later[FAKE_DUMP_BYTES];
    fake_ui_dump(first);
    fake_ui_advance(3000);
    fake_ui_dump(later);
    TEST_ASSERT_TRUE(strcmp(first, later) != 0);
    TEST_ASSERT_EQUAL_STRING("phone_alert", top());
}

// ticket 056, E-3 and E-6
static void test_the_last_word_of_a_long_message_comes_into_view(void)
{
    static const char heading[] = "Ann from the office downstairs";
    static char body[AKA_PHONE_ALERT_BODY_BYTES];
    while (strlen(body) < 170) { // with the last word, it just fits
        strcat(body, "some words ");
    }
    strcat(body, "zebra");
    TEST_ASSERT_TRUE(strlen(heading) + strlen(body) >= 200);
    aka_phone_alert_show("Messages", heading, body, false);
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("Messages", look_spy.title);
    TEST_ASSERT_EQUAL_STRING_LEN(heading, look_spy.text, strlen(heading));
    TEST_ASSERT_NOT_NULL(strstr(look_spy.text, body));
    // The text waits, moves a pixel each 100 ms and waits at its end, where the
    // last word stands at the right of the box.
    const int to_move = aka_type_mini_width(look_spy.text) - 72;
    for (int ms = 0; ms < 1000 + to_move * 100 + 500; ms += 100) {
        fake_ui_advance(100);
    }
    aka_lcd_fb_t end;
    aka_lcd_snapshot(&end);
    aka_lcd_clear();
    const int width = aka_type_mini_width("zebra");
    aka_type_mini("zebra", 78 - width, 37, AKA_INK_DARK);
    aka_lcd_fb_t word;
    aka_lcd_snapshot(&word);
    for (int y = 37; y < 42; y++) {
        for (int x = 78 - width; x < 78; x++) {
            TEST_ASSERT_EQUAL(aka_fb_get(&word, x, y), aka_fb_get(&end, x, y));
        }
    }
}

static void test_a_message_without_a_heading_is_its_body(void)
{
    aka_phone_alert_show("Mail", "", "two\nlines", false);
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("Mail", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("two lines", look_spy.text);
}

static void test_a_key_closes_it(void)
{
    notice("Bob");
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL_STRING("now", top());
    notice("Bob");
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("now", top());
}

static void test_the_next_notice_shows_after_one_that_was_replaced_is_closed(void)
{
    notice("Bob");
    notice("Cleo");
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    call();
    TEST_ASSERT_EQUAL_STRING("phone_alert", top());
    notice("Dan"); // follows the call
    time_up();
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    notice("Eve");
    TEST_ASSERT_EQUAL_STRING("phone_alert", top());
}

static void test_covered_until_its_time_was_up_it_goes_at_once(void)
{
    notice("Bob");
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("menu"));
    fake_ui_pump();
    time_up();
    TEST_ASSERT_EQUAL_STRING("menu", top());
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("now", top());
}

static void test_phone_in_the_menu_opens_now_playing_for_the_phone(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("menu"));
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("phone"));
    fake_ui_pump();
    TEST_ASSERT_EQUAL(1, shown);
    TEST_ASSERT_EQUAL_STRING("now", top());
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
}

static void test_phone_switched_off_says_so(void)
{
    enabled = false;
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("phone"));
    fake_ui_pump();
    TEST_ASSERT_EQUAL(0, shown);
    TEST_ASSERT_EQUAL_STRING("phone", top());
    TEST_ASSERT_EQUAL_STRING("Phone is off", look_spy.text);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_notice_shows_for_five_seconds);
    RUN_TEST(test_a_newer_notice_takes_its_place);
    RUN_TEST(test_two_at_once_make_one_screen);
    RUN_TEST(test_a_call_keeps_its_time_and_a_message_follows);
    RUN_TEST(test_a_call_takes_the_place_of_a_message);
    RUN_TEST(test_long_text_scrolls);
    RUN_TEST(test_the_last_word_of_a_long_message_comes_into_view);
    RUN_TEST(test_a_message_without_a_heading_is_its_body);
    RUN_TEST(test_a_key_closes_it);
    RUN_TEST(test_the_next_notice_shows_after_one_that_was_replaced_is_closed);
    RUN_TEST(test_covered_until_its_time_was_up_it_goes_at_once);
    RUN_TEST(test_phone_in_the_menu_opens_now_playing_for_the_phone);
    RUN_TEST(test_phone_switched_off_says_so);
    return UNITY_END();
}
