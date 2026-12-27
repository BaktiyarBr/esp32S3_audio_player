// Registration, ranges, secrets, events and a broken NVS (FR-1, FR-7, E-8, E-9).
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_player.h"
#include "aka_settings.h"
#include "aka_settings_priv.h"
#include "fake_settings.h"
#include "host_log.h"
#include "unity.h"

// A component of its own, as a later ticket would declare them.
AKA_SETTING(test_level, INT, 3, 0, 10, 0);
AKA_SETTING(test_password, STRING, "", 0, 63, AKA_SETTING_SECRET);
AKA_SETTING_ITEM(test_level, "Test level", 500);

static aka_console_cmd_t *command;
static char reason[128];
static char output[4096];

void aka_console_register(aka_console_cmd_t *cmd)
{
    command = cmd;
}

esp_err_t aka_console_fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(reason, sizeof(reason), format, args);
    va_end(args);
    return ESP_FAIL;
}

// Runs `settings ...` and keeps what it printed.
static esp_err_t run(const char *verb, const char *key, const char *value)
{
    char words[4][64] = {"settings"};
    char *argv[5] = {words[0]};
    int argc = 1;
    const char *const given[] = {verb, key, value};
    for (int i = 0; i < 3 && given[i] != NULL; i++, argc++) {
        snprintf(words[argc], sizeof(words[argc]), "%s", given[i]);
        argv[argc] = words[argc];
    }
    reason[0] = '\0';
    memset(output, 0, sizeof(output));
    FILE *const real = stdout;
    FILE *const capture = fmemopen(output, sizeof(output) - 1, "w");
    TEST_ASSERT_NOT_NULL(capture);
    stdout = capture;
    const esp_err_t err = command->fn(argc, argv);
    stdout = real;
    fclose(capture);
    return err;
}

void setUp(void)
{
    fake_store_reset();
    fake_devices_reset();
    fake_play_reset();
    aka_settings_store_reset();
    aka_settings_builtin_reset();
    aka_settings_state_reset();
    aka_host_log_reset();
}

void tearDown(void) {}

static void test_out_of_range_is_rejected_and_changes_nothing(void)
{
    TEST_ASSERT_EQUAL(ESP_FAIL, run("set", "test_level", "11"));
    TEST_ASSERT_EQUAL_STRING("out of range", reason);
    TEST_ASSERT_EQUAL(0, fake_store.events);
    TEST_ASSERT_FALSE(fake_nvs_has("test_level"));
    TEST_ASSERT_EQUAL(3, aka_settings_int("test_level", -1));

    TEST_ASSERT_EQUAL(ESP_FAIL, run("set", "test_level", "seven"));
    TEST_ASSERT_EQUAL(ESP_FAIL, run("set", "test_level", "99999999999"));
}

static void test_secret_is_write_only_and_listed_as_stars(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, run("set", "test_level", "7"));
    TEST_ASSERT_EQUAL(ESP_OK, run("set", "test_password", "hunter2"));
    TEST_ASSERT_NULL(strstr(output, "hunter2"));
    TEST_ASSERT_EQUAL(2, fake_store.events); // one for each accepted set

    TEST_ASSERT_EQUAL(ESP_OK, run("list", NULL, NULL));
    TEST_ASSERT_NOT_NULL(strstr(output, "settings: test_level=7\n"));
    TEST_ASSERT_NOT_NULL(strstr(output, "settings: test_password=***\n"));
    TEST_ASSERT_NULL(strstr(output, "hunter2"));
    TEST_ASSERT_NULL(strstr(aka_host_log_text(), "hunter2"));

    TEST_ASSERT_EQUAL(ESP_OK, run("get", "test_password", NULL));
    TEST_ASSERT_EQUAL_STRING("settings: test_password=***\n", output);

    char real[64]; // the component that owns it reads it
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_get_str("test_password", real, sizeof(real)));
    TEST_ASSERT_EQUAL_STRING("hunter2", real);
}

static void test_get_set_and_unknown_key(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, run("set", "backlight", "70"));
    TEST_ASSERT_EQUAL_STRING("settings: backlight=70\n", output);
    TEST_ASSERT_EQUAL(70, fake_devices.backlight); // applied at once
    TEST_ASSERT_EQUAL_STRING("backlight", fake_store.last_key);
    TEST_ASSERT_EQUAL(ESP_OK, run("get", "backlight", NULL));
    TEST_ASSERT_EQUAL_STRING("settings: backlight=70\n", output);

    TEST_ASSERT_EQUAL(ESP_FAIL, run("get", "nosuchkey", NULL));
    TEST_ASSERT_EQUAL_STRING("unknown key", reason);
    TEST_ASSERT_EQUAL(ESP_FAIL, run("set", "nosuchkey", "1"));
    TEST_ASSERT_EQUAL_STRING("unknown key", reason);
    TEST_ASSERT_EQUAL(ESP_OK, run("set", "gapless", "off"));
    TEST_ASSERT_FALSE(fake_devices.gapless);
}

static void test_values_survive_a_restart(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("volume", 44));
    aka_settings_store_reset(); // the RAM is gone, NVS is not
    int32_t volume = 0;
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_get_int("volume", &volume));
    TEST_ASSERT_EQUAL(44, volume);
}

static void test_reset_erases_all_and_the_queue_file(void)
{
    aka_queue_entry_t entry = {.path = "/sdcard/a.flac"};
    TEST_ASSERT_EQUAL(ESP_OK, aka_queue_append(&entry));
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("volume", 77));
    char file[240];
    snprintf(file, sizeof(file), "%s/queue.txt", fake_store.queue_dir);
    FILE *saved = fopen(file, "r");
    TEST_ASSERT_NOT_NULL(saved);
    fclose(saved);

    TEST_ASSERT_EQUAL(ESP_OK, run("reset", NULL, NULL));
    TEST_ASSERT_EQUAL(1, fake_store.reboots);
    TEST_ASSERT_NULL(fopen(file, "r"));
    TEST_ASSERT_FALSE(fake_nvs_has("volume"));

    aka_settings_state_save(); // the shutdown handler must not bring it back
    TEST_ASSERT_NULL(fopen(file, "r"));
    aka_settings_store_reset();
    TEST_ASSERT_EQUAL(30, aka_settings_int("volume", -1));
}

static void test_a_reset_that_cannot_erase_says_so_and_saving_goes_on(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_set_int("volume", 20));
    fake_store.write_error = ESP_FAIL;
    TEST_ASSERT_EQUAL(ESP_FAIL, run("reset", NULL, NULL));
    TEST_ASSERT_NOT_NULL(strstr(reason, "reset failed"));
    TEST_ASSERT_EQUAL(0, fake_store.reboots);

    fake_store.write_error = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, aka_player_play("/sdcard/a.flac"));
    aka_settings_state_tick(0);
    aka_settings_state_tick(500); // the track has settled
    fake_play.session.position_ms = 5000;
    aka_settings_state_save();
    TEST_ASSERT_EQUAL(5000, aka_settings_int("pos_ms", -1));
}

static void test_nvs_that_does_not_open_gives_defaults(void)
{
    fake_nvs_put_int("volume", 90);
    fake_store.open_error = ESP_FAIL;
    TEST_ASSERT_EQUAL(30, aka_settings_int("volume", -1));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "settings: nvs error"));
    // It goes on: a set holds for this run and says that it was not kept.
    TEST_ASSERT_EQUAL(ESP_FAIL, aka_settings_set_int("volume", 20));
    TEST_ASSERT_EQUAL(20, aka_settings_int("volume", -1));
    TEST_ASSERT_EQUAL(20, fake_devices.volume);
}

static void test_nvs_that_cannot_be_read_or_written_gives_defaults(void)
{
    fake_nvs_put_int("volume", 90);
    fake_nvs_put_str("language", "de");
    fake_store.read_error = ESP_FAIL;
    TEST_ASSERT_EQUAL(30, aka_settings_int("volume", -1));
    char code[8];
    TEST_ASSERT_EQUAL(ESP_OK, aka_settings_get_str("language", code, sizeof(code)));
    TEST_ASSERT_EQUAL_STRING("en", code);
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "settings: nvs error"));

    fake_store.write_error = ESP_ERR_NO_MEM; // full
    aka_host_log_reset();
    TEST_ASSERT_EQUAL(ESP_FAIL, run("set", "test_level", "5"));
    TEST_ASSERT_NOT_NULL(strstr(reason, "nvs error"));
    TEST_ASSERT_NOT_NULL(strstr(aka_host_log_text(), "settings: nvs error"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_out_of_range_is_rejected_and_changes_nothing);
    RUN_TEST(test_secret_is_write_only_and_listed_as_stars);
    RUN_TEST(test_get_set_and_unknown_key);
    RUN_TEST(test_values_survive_a_restart);
    RUN_TEST(test_reset_erases_all_and_the_queue_file);
    RUN_TEST(test_a_reset_that_cannot_erase_says_so_and_saving_goes_on);
    RUN_TEST(test_nvs_that_does_not_open_gives_defaults);
    RUN_TEST(test_nvs_that_cannot_be_read_or_written_gives_defaults);
    return UNITY_END();
}
