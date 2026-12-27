// The setup screen and "Forget nets": what their keys do. The UI, the mode
// manager and the store are stand-ins here.
#include <stdio.h>
#include <string.h>

#include "aka_mode.h"
#include "aka_settings.h"
#include "aka_ui.h"
#include "aka_ui_widgets.h"
#include "aka_wifi_priv.h"
#include "unity.h"

static const aka_screen_t *screens[4];
static int screen_count;
static int pops;
static int shows;
static const char *mode = "local";
static char requested[16];
static int switched_off;
static int forgotten;
static char drawn[256];

void aka_screen_register(aka_screen_t *screen)
{
    screens[screen_count++] = screen;
}

void aka_setting_item_register(aka_setting_item_t *item)
{
    (void)item;
}

esp_err_t aka_ui_show(const char *name)
{
    (void)name;
    shows++;
    return ESP_OK;
}

esp_err_t aka_ui_pop(void)
{
    pops++;
    return ESP_OK;
}

void aka_ui_redraw(void) {}

void aka_ui_header(int y, const char *title, const char *right)
{
    (void)y;
    (void)title;
    (void)right;
}

void aka_lcd_text(int x, int y, aka_lcd_font_t font, const char *text)
{
    (void)x;
    (void)y;
    (void)font;
    strncat(drawn, text, sizeof(drawn) - strlen(drawn) - 1);
    strncat(drawn, "|", sizeof(drawn) - strlen(drawn) - 1);
}

const char *aka_mode_current(void)
{
    return mode;
}

esp_err_t aka_mode_request(const char *name)
{
    snprintf(requested, sizeof(requested), "%s", name);
    return ESP_OK;
}

void aka_wifi_port_lock(void) {}
void aka_wifi_port_unlock(void) {}

void aka_wifi_port_notice(const char *text)
{
    (void)text;
}

esp_err_t aka_wifi_send(const aka_wifi_msg_t *msg)
{
    switched_off += msg->type == AKA_WIFI_MSG_OFF;
    return ESP_OK;
}

esp_err_t aka_wifi_store_forget_all(void)
{
    forgotten++;
    return ESP_OK;
}

static const aka_screen_ops_t *screen(const char *name)
{
    for (int i = 0; i < screen_count; i++) {
        if (strcmp(screens[i]->name, name) == 0) {
            return screens[i]->ops;
        }
    }
    TEST_FAIL_MESSAGE(name);
    return NULL;
}

static bool press(const char *name, aka_key_id_t key, aka_key_action_t action)
{
    const aka_event_key_t event = {.key = key, .action = action};
    return screen(name)->on_event(&event);
}

void setUp(void)
{
    aka_wifi_port_setup_screen(NULL, NULL);
    mode = "local";
    requested[0] = '\0';
    drawn[0] = '\0';
    pops = shows = switched_off = forgotten = 0;
}

void tearDown(void)
{
    screen("wifi_setup")->on_leave();
}

static void test_shows_the_network_and_password(void)
{
    aka_wifi_port_setup_screen("aka_walkman-BEEF", "12345678");
    TEST_ASSERT_EQUAL_INT(1, shows);
    screen("wifi_setup")->draw();
    TEST_ASSERT_NOT_NULL(strstr(drawn, "aka_walkman-BEEF|"));
    TEST_ASSERT_NOT_NULL(strstr(drawn, "12345678|"));
}

static void test_closing_the_access_point_takes_the_screen_away(void)
{
    aka_wifi_port_setup_screen("aka_walkman-BEEF", "12345678");
    screen("wifi_setup")->on_enter();
    aka_wifi_port_setup_screen(NULL, NULL);
    TEST_ASSERT_EQUAL_INT(1, pops);
}

static void test_back_ends_the_setup_mode(void)
{
    mode = "setup";
    aka_wifi_port_setup_screen("aka_walkman-BEEF", "12345678");
    TEST_ASSERT_TRUE(press("wifi_setup", AKA_KEY_MX4, AKA_KEY_RELEASE));
    TEST_ASSERT_EQUAL_STRING("local", requested);
    TEST_ASSERT_EQUAL_INT(0, switched_off);
}

static void test_back_closes_a_portal_that_opened_by_itself(void)
{
    mode = "airplay";
    aka_wifi_port_setup_screen("aka_walkman-BEEF", "12345678");
    TEST_ASSERT_TRUE(press("wifi_setup", AKA_KEY_MX4, AKA_KEY_RELEASE));
    TEST_ASSERT_EQUAL_INT(1, switched_off);
    TEST_ASSERT_EQUAL_STRING("", requested);
}

static void test_a_held_back_key_is_the_lock_and_cancels_nothing(void)
{
    mode = "setup";
    aka_wifi_port_setup_screen("aka_walkman-BEEF", "12345678");
    TEST_ASSERT_FALSE(press("wifi_setup", AKA_KEY_MX4, AKA_KEY_LONG));
    TEST_ASSERT_FALSE(press("wifi_setup", AKA_KEY_MX4, AKA_KEY_RELEASE));
    TEST_ASSERT_EQUAL_STRING("", requested);
}

// The access point closed while another screen covered this one.
static void test_a_screen_left_behind_goes_and_switches_nothing_off(void)
{
    mode = "airplay";
    screen("wifi_setup")->on_enter();
    TEST_ASSERT_EQUAL_INT(1, pops);
    TEST_ASSERT_FALSE(press("wifi_setup", AKA_KEY_MX4, AKA_KEY_RELEASE));
    TEST_ASSERT_EQUAL_INT(0, switched_off);
}

static void test_forget_asks_for_a_push(void)
{
    TEST_ASSERT_FALSE(press("wifi_forget", AKA_KEY_MX4, AKA_KEY_RELEASE));
    TEST_ASSERT_EQUAL_INT(0, forgotten);
    TEST_ASSERT_TRUE(press("wifi_forget", AKA_KEY_ENC, AKA_KEY_PUSH));
    TEST_ASSERT_EQUAL_INT(1, forgotten);
    TEST_ASSERT_EQUAL_INT(1, pops);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_shows_the_network_and_password);
    RUN_TEST(test_closing_the_access_point_takes_the_screen_away);
    RUN_TEST(test_back_ends_the_setup_mode);
    RUN_TEST(test_back_closes_a_portal_that_opened_by_itself);
    RUN_TEST(test_a_held_back_key_is_the_lock_and_cancels_nothing);
    RUN_TEST(test_a_screen_left_behind_goes_and_switches_nothing_off);
    RUN_TEST(test_forget_asks_for_a_push);
    return UNITY_END();
}
