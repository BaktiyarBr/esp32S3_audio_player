// The `ui` console command and the demo screen.
#include <stdio.h>
#include <string.h>

#include "aka_console_priv.h"
#include "aka_look.h"
#include "fake_ui.h"
#include "unity.h"

void setUp(void)
{
    fake_ui_start();
}

void tearDown(void) {}

static void run(const char *line)
{
    aka_console_execute(line);
    TEST_ASSERT_EQUAL(0, fake_ui.queued); // done when the command returns
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void shows_the_demo(char out[FAKE_DUMP_BYTES])
{
    fake_ui_advance(1000); // past a slide
    fake_ui_dump(out);
}

static void test_the_demo_follows_the_knob(void)
{
    char first[FAKE_DUMP_BYTES];
    char later[FAKE_DUMP_BYTES];
    run("ui show demo");
    shows_the_demo(first);
    run("ui key enc rot +2");
    shows_the_demo(later);
    TEST_ASSERT_TRUE(strcmp(first, later) != 0);

    run("ui key enc rot -2");
    shows_the_demo(later);
    TEST_ASSERT_EQUAL_STRING(first, later);
}

// The demo shows sample values, whatever the board's state is.
static void test_demo_looks_the_same_with_any_battery_and_states(void)
{
    char plain[FAKE_DUMP_BYTES];
    char other[FAKE_DUMP_BYTES];
    run("ui show demo");
    shows_the_demo(plain);

    fake_ui.battery_percent = 3;
    fake_ui.charging = true;
    aka_ui_status_set(AKA_ICON_LOCK, true);
    fake_ui_pump();
    shows_the_demo(other);

    TEST_ASSERT_EQUAL_STRING(plain, other);
    aka_ui_status_set(AKA_ICON_LOCK, false);
}

static void test_show_and_back(void)
{
    run("ui show demo");
    run("ui show menu");
    TEST_ASSERT_EQUAL_STRING("menu", top());
    run("ui back");
    TEST_ASSERT_EQUAL_STRING("demo", top());
    run("ui back");
    run("ui back");
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_key_reaches_the_screen(void)
{
    run("ui show demo");
    run("ui key mx4 press");
    run("ui key mx4 release");
    TEST_ASSERT_EQUAL_STRING("home", top());
    run("ui key mx4 release");
    TEST_ASSERT_EQUAL_STRING("menu", top());
}

static void test_the_demo_opens_a_popup_on_push(void)
{
    run("ui show demo");
    run("ui key enc push");
    TEST_ASSERT_TRUE(fake_ui.ui.popup.shown);
    TEST_ASSERT_EQUAL_STRING("Play", fake_ui.ui.popup.text);

    run("ui key enc push");

    TEST_ASSERT_FALSE(fake_ui.ui.popup.shown);
}

static void test_toast_takes_quoted_text(void)
{
    run("ui toast \"Hello there\"");

    TEST_ASSERT_TRUE(fake_ui.ui.toast.shown);
    TEST_ASSERT_EQUAL_STRING("Hello there", fake_ui.ui.toast.text);
}

static void test_bad_arguments_change_nothing(void)
{
    static const char *const lines[] = {
        "ui",
        "ui nosuch",
        "ui show",
        "ui show nosuch",
        "ui back now",
        "ui toast",
        "ui toast two words",
        "ui key",
        "ui key enc",
        "ui key nosuch press",
        "ui key mx1 nosuch",
        "ui key enc rot",
        "ui key enc rot 0",
        "ui key enc rot 1x",
        "ui key enc rot \"\"",
        "ui key enc rot 40000",
        "ui key mx1 rot 1",
        "ui key mx1 press 1",
    };
    aka_lcd_fb_t before;
    aka_lcd_snapshot(&before);

    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        run(lines[i]);
    }

    aka_lcd_fb_t after;
    aka_lcd_snapshot(&after);
    TEST_ASSERT_EQUAL_MEMORY(before.bytes, after.bytes, sizeof(before.bytes));
    TEST_ASSERT_EQUAL(1, fake_ui.ui.depth);
    TEST_ASSERT_FALSE(fake_ui.ui.toast.shown);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_demo_follows_the_knob);
    RUN_TEST(test_demo_looks_the_same_with_any_battery_and_states);
    RUN_TEST(test_show_and_back);
    RUN_TEST(test_key_reaches_the_screen);
    RUN_TEST(test_the_demo_opens_a_popup_on_push);
    RUN_TEST(test_toast_takes_quoted_text);
    RUN_TEST(test_bad_arguments_change_nothing);
    return UNITY_END();
}
