// What the profile import screen hands to the looks' kit (ticket 056, E-3).
#include "aka_hp_task.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static aka_hp_import_state_t state;
static int starts;

void aka_hp_task_import_start(void)
{
    starts++;
}

aka_hp_import_state_t aka_hp_task_import_state(void)
{
    return state;
}

static const char *shown(aka_hp_import_state_t now)
{
    state = now;
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("Profiles", look_spy.title);
    return look_spy.text;
}

void setUp(void)
{
    state = (aka_hp_import_state_t){0};
    starts = 0;
    fake_ui_start();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("profile_import"));
    fake_ui_pump(); // entered while no import runs
}

void tearDown(void) {}

static void test_says_how_the_import_goes(void)
{
    TEST_ASSERT_EQUAL_STRING("Importing...", shown((aka_hp_import_state_t){.running = true}));
    TEST_ASSERT_EQUAL_INT(1, starts);
    TEST_ASSERT_EQUAL_STRING("Import failed. See card .aka/profiles",
                             shown((aka_hp_import_state_t){.done = true, .err = ESP_FAIL}));
    TEST_ASSERT_EQUAL_STRING(
        "Imported 3  Failed 1",
        shown((aka_hp_import_state_t){.done = true, .result = {.imported = 3, .failed = 1}}));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_says_how_the_import_goes);
    return UNITY_END();
}
