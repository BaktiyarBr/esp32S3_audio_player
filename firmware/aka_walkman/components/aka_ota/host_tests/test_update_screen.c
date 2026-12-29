// What the update screen hands to the looks' kit (ticket 056, E-3).
#include "aka_ota_app.h"
#include "aka_ota_files.h"
#include "esp_app_desc.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

static bool file_there;
static aka_ota_result_t last;
static int installs;

bool aka_ota_files_present(const char *dir)
{
    (void)dir;
    return file_there;
}

void aka_ota_app_start_from_menu(void)
{
    installs++;
}

aka_ota_result_t aka_ota_app_last_result(void)
{
    return last;
}

const char *aka_ota_result_text(aka_ota_result_t result)
{
    (void)result;
    return "bad signature";
}

const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t running = {.version = "1.4.0"};
    return &running;
}

static const char *show(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("update"));
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("Update", look_spy.title);
    return look_spy.text;
}

void setUp(void)
{
    file_there = false;
    last = AKA_OTA_NO_FILE;
    installs = 0;
    fake_ui_start();
}

void tearDown(void) {}

static void test_no_file_says_where_it_goes(void)
{
    TEST_ASSERT_EQUAL_STRING("No update file - /update on the card - now 1.4.0", show());
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL_INT(0, installs);
}

static void test_a_file_and_the_last_failure(void)
{
    file_there = true;
    last = AKA_OTA_NO_FILE + 1;
    TEST_ASSERT_EQUAL_STRING("File found - Push knob to install - now 1.4.0 - bad signature",
                             show());
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL_INT(1, installs);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_file_says_where_it_goes);
    RUN_TEST(test_a_file_and_the_last_failure);
    return UNITY_END();
}
