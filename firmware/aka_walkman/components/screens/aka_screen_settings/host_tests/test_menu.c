// The settings menu: its rows, the knob, the factory reset popup (FR-4, FR-5,
// FR-7).
#include <string.h>

#include "aka_look.h"
#include "aka_screen_settings_priv.h"
#include "aka_settings_builtin.h"
#include "aka_settings_priv.h"
#include "fake_settings.h"
#include "fake_ui.h"
#include "host_log.h"
#include "unity.h"

// A later ticket's setting and screen row.
AKA_SETTING(test_flag, BOOL, 0, 0, 1, 0);
AKA_SETTING_ITEM(test_flag, "Added", 500);
AKA_SETTING(test_pin, INT, 0, 0, 9999, AKA_SETTING_SECRET);
AKA_SETTING_ITEM(test_pin, "Pin", 510);

// Stands in for the hidden animation.
static void secret_draw(void) {}
static const aka_screen_ops_t SECRET_OPS = {.draw = secret_draw};
AKA_SCREEN(animation, SECRET_OPS);

static int stack_logs;

void aka_screen_settings_port_watch(bool visible)
{
    (void)visible;
}
const char *aka_screen_settings_port_version(void)
{
    return "0.1.0";
}
const char *aka_screen_settings_port_idf(void)
{
    return "v6.1";
}
void aka_screen_settings_port_log_stack(void)
{
    stack_logs++;
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void push_knob(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}

static void turn(int steps)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps);
}

static void click_back(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
}

static int32_t value_of(const char *key)
{
    return aka_settings_int(key, -100);
}

// The row of the screen's list whose setting or screen is `target`.
static int row_of(const char *target)
{
    const aka_setting_item_t *rows[32];
    const int count = aka_settings_items(rows, 32);
    for (int i = 0; i < count; i++) {
        if (strcmp(rows[i]->target, target) == 0) {
            return i;
        }
    }
    TEST_FAIL_MESSAGE(target);
    return 0;
}

static void go_to(const char *target)
{
    turn(-100);
    const int row = row_of(target);
    if (row > 0) {
        turn(row);
    }
    fake_ui_advance(800); // the rows have slid to their places
}

void setUp(void)
{
    fake_store_reset();
    fake_devices_reset();
    fake_play_reset();
    aka_settings_store_reset();
    aka_settings_builtin_reset();
    aka_settings_state_reset();
    fake_ui_start();
    aka_settings_builtin_apply();
    aka_screen_settings_apply_looks(); // as at boot
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("settings"));
    fake_ui_pump();
    turn(-100); // the screen keeps its selection between visits
    aka_host_log_reset();
}

void tearDown(void)
{
    // Out of the edit mode, and of the screen.
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("home"));
    fake_ui_pump();
}

static void test_shows_the_first_rows_with_their_values(void)
{
    fake_ui_assert_golden("settings_menu.txt");
}

static void test_look_and_motion_are_the_first_rows(void)
{
    TEST_ASSERT_EQUAL(0, row_of("look"));
    TEST_ASSERT_EQUAL(1, row_of("motion"));
}

static void test_the_look_changes_at_once(void)
{
    char value[24];
    TEST_ASSERT_EQUAL(AKA_LOOK_CASSETTE, aka_look());
    push_knob(); // Look
    turn(1);
    TEST_ASSERT_EQUAL(AKA_LOOK_LOUD, aka_look());
    TEST_ASSERT_EQUAL(1, value_of("look"));
    aka_screen_settings_value("look", value, sizeof(value));
    TEST_ASSERT_EQUAL_STRING("Loud type", value);
    turn(5); // there are only two
    TEST_ASSERT_EQUAL(1, value_of("look"));
    push_knob();
    fake_ui_assert_golden("settings_loud.txt");
}

static void test_a_stored_look_out_of_range_reads_as_cassette(void)
{
    aka_look_set(AKA_LOOK_LOUD);
    fake_nvs_put_int("look", 7);
    aka_settings_store_reset(); // as after a restart

    aka_screen_settings_apply_looks();

    TEST_ASSERT_EQUAL(AKA_LOOK_CASSETTE, value_of("look"));
    TEST_ASSERT_EQUAL(AKA_LOOK_CASSETTE, aka_look());
}

static void test_motion_off_stops_all_moving(void)
{
    go_to("motion");
    TEST_ASSERT_TRUE(aka_ui_may_move());
    push_knob();
    turn(2);
    TEST_ASSERT_EQUAL(AKA_MOTION_OFF, value_of("motion"));
    TEST_ASSERT_FALSE(aka_ui_may_move());
}

static void test_the_knob_changes_a_number_and_saves_each_step(void)
{
    go_to("volume");
    push_knob();
    turn(-5);
    TEST_ASSERT_EQUAL(25, value_of("volume"));
    TEST_ASSERT_EQUAL(25, fake_devices.volume);
    fake_ui_assert_golden("settings_edit.txt");
    push_knob(); // done: the knob moves the selection again
    turn(1);
    push_knob(); // EQ preset
    turn(2);
    TEST_ASSERT_EQUAL(25, value_of("volume"));
    TEST_ASSERT_EQUAL(AKA_DSP_PRESET_BASS, value_of("eq_preset"));
}

static void test_back_ends_the_change_before_it_leaves_the_screen(void)
{
    go_to("volume");
    push_knob();
    click_back();
    TEST_ASSERT_EQUAL_STRING("settings", top());
    turn(1);
    TEST_ASSERT_EQUAL(30, value_of("volume"));
    stack_logs = 0;
    click_back();
    TEST_ASSERT_EQUAL_STRING("home", top());
    TEST_ASSERT_EQUAL(1, stack_logs);
}

static void test_on_off_rows_toggle_on_a_push(void)
{
    go_to("gapless");
    push_knob();
    TEST_ASSERT_EQUAL(0, value_of("gapless"));
    TEST_ASSERT_FALSE(fake_devices.gapless);
    go_to("test_flag"); // added from outside, with no edit of the screen
    push_knob();
    TEST_ASSERT_EQUAL(1, value_of("test_flag"));
}

static void test_the_menu_offers_fixed_steps(void)
{
    char value[24];
    go_to("autooff");
    push_knob();
    turn(2);
    TEST_ASSERT_EQUAL(15, value_of("autooff"));
    aka_screen_settings_value("autooff", value, sizeof(value));
    TEST_ASSERT_EQUAL_STRING("15m", value);
    turn(10);
    TEST_ASSERT_EQUAL(60, value_of("autooff"));
    turn(-10);
    aka_screen_settings_value("autooff", value, sizeof(value));
    TEST_ASSERT_EQUAL_STRING("Off", value);
    push_knob();

    go_to("contrast");
    push_knob();
    turn(-100);
    TEST_ASSERT_EQUAL(30, value_of("contrast")); // the screen stays readable
    push_knob();

    go_to("backlight");
    push_knob();
    turn(-100);
    TEST_ASSERT_EQUAL(0, value_of("backlight"));
}

static void test_a_secret_number_is_not_shown_or_changed(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("test_pin", 1234));
    char value[24];
    aka_screen_settings_value("test_pin", value, sizeof(value));
    TEST_ASSERT_EQUAL_STRING("***", value);
    go_to("test_pin");
    push_knob();
    turn(1); // moves the selection: nothing is being changed
    TEST_ASSERT_EQUAL(1234, value_of("test_pin"));
}

static void test_about_shows_the_version(void)
{
    go_to("settings_about");
    push_knob();
    TEST_ASSERT_EQUAL_STRING("settings_about", top());
    fake_ui_assert_golden("settings_about.txt");
}

static void test_the_code_on_about_opens_the_hidden_screen(void)
{
    go_to("settings_about");
    push_knob();
    turn(1);
    turn(1);
    turn(-1);
    turn(-1);
    for (int i = 0; i < 2; i++) {
        fake_ui_key(AKA_KEY_MX2, AKA_KEY_PRESS, 0);
        fake_ui_key(AKA_KEY_MX2, AKA_KEY_RELEASE, 0);
        fake_ui_key(AKA_KEY_MX3, AKA_KEY_PRESS, 0);
        fake_ui_key(AKA_KEY_MX3, AKA_KEY_RELEASE, 0);
    }
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX1, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("settings_about", top());
    push_knob();
    TEST_ASSERT_EQUAL_STRING("animation", top());
    click_back();
    TEST_ASSERT_EQUAL_STRING("settings_about", top());
    click_back();
    TEST_ASSERT_EQUAL_STRING("settings", top());
}

static void test_factory_reset_asks_first(void)
{
    go_to("factory_reset");
    push_knob();
    fake_ui_assert_golden("settings_reset.txt");
    click_back(); // no
    TEST_ASSERT_EQUAL(0, fake_store.reboots);

    push_knob();
    push_knob(); // yes
    TEST_ASSERT_EQUAL(1, fake_store.reboots);
    TEST_ASSERT_TRUE(fake_store.reboot_reset_first);

    TEST_ASSERT_NOT_NULL(fake_store.reboot_failed);
    aka_host_log_reset();
    fake_store.reboot_failed(); // as the reset task does
    fake_ui_pump();
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "toast Reset failed"));
}

static void test_a_value_that_cannot_be_kept_says_so(void)
{
    fake_store.write_error = ESP_ERR_NO_MEM;
    go_to("volume");
    push_knob();
    turn(-1);
    TEST_ASSERT_EQUAL(29, fake_devices.volume);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "toast Not saved"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_shows_the_first_rows_with_their_values);
    RUN_TEST(test_look_and_motion_are_the_first_rows);
    RUN_TEST(test_the_look_changes_at_once);
    RUN_TEST(test_a_stored_look_out_of_range_reads_as_cassette);
    RUN_TEST(test_motion_off_stops_all_moving);
    RUN_TEST(test_the_knob_changes_a_number_and_saves_each_step);
    RUN_TEST(test_back_ends_the_change_before_it_leaves_the_screen);
    RUN_TEST(test_on_off_rows_toggle_on_a_push);
    RUN_TEST(test_the_menu_offers_fixed_steps);
    RUN_TEST(test_a_secret_number_is_not_shown_or_changed);
    RUN_TEST(test_about_shows_the_version);
    RUN_TEST(test_the_code_on_about_opens_the_hidden_screen);
    RUN_TEST(test_factory_reset_asks_first);
    RUN_TEST(test_a_value_that_cannot_be_kept_says_so);
    return UNITY_END();
}
