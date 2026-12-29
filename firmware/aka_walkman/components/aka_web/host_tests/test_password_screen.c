// What the web password screen hands to the looks' kit (ticket 056, E-3).
#include <stdio.h>
#include <string.h>

#include "aka_settings.h"
#include "esp_random.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static char stored[64];

esp_err_t aka_settings_get_str(const char *key, char *out, size_t size)
{
    (void)key;
    snprintf(out, size, "%s", stored);
    return ESP_OK;
}

esp_err_t aka_settings_set_str(const char *key, const char *value)
{
    (void)key;
    snprintf(stored, sizeof(stored), "%s", value);
    return ESP_OK;
}

uint32_t esp_random(void)
{
    return 0; // the first letter of the alphabet, every time
}

static void show(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("web_password_screen"));
    aka_ui_redraw();
    fake_ui_pump();
}

static void push(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}

void setUp(void)
{
    stored[0] = '\0';
    fake_ui_start();
}

void tearDown(void)
{
    (void)aka_ui_show("home");
    fake_ui_pump();
}

static void test_one_push_makes_a_password_and_shows_it(void)
{
    show();
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("No password", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Web is read only - Push: make one - Turn: more", look_spy.text);
    push();
    TEST_ASSERT_EQUAL_STRING("aaaaaaaaaa", stored);
    // In Cassette it is the line that does not scroll, in Loud type the large one.
    TEST_ASSERT_EQUAL_STRING("aaaaaaaaaa", look_spy.text);
    TEST_ASSERT_EQUAL_STRING("Write it down: web password, small letters. Push: back",
                             look_spy.title);
    TEST_ASSERT_TRUE(aka_type_mini_width(look_spy.text) <= 72);
    aka_look_set(AKA_LOOK_LOUD);
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("aaaaaaaaaa", look_spy.title);
    TEST_ASSERT_TRUE(aka_type_bold_width(look_spy.title) <= 80);
    aka_look_set(AKA_LOOK_CASSETTE);
}

static void test_turning_brings_the_choices(void)
{
    snprintf(stored, sizeof(stored), "secret");
    show();
    TEST_ASSERT_EQUAL_STRING("Password set", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Web password needed to change - Push: back - Turn: more",
                             look_spy.text);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 2);
    TEST_ASSERT_EQUAL(LOOK_SPY_ROWS, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("Password set", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("Back", look_spy_row(1));
    TEST_ASSERT_EQUAL_STRING("New", look_spy_row(2));
    TEST_ASSERT_EQUAL_STRING("Remove", look_spy_row(3));
    push();
    TEST_ASSERT_EQUAL_STRING("", stored);
    TEST_ASSERT_EQUAL_STRING("No password", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Web is read only - Push: back - Turn: more", look_spy.text);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_one_push_makes_a_password_and_shows_it);
    RUN_TEST(test_turning_brings_the_choices);
    return UNITY_END();
}
