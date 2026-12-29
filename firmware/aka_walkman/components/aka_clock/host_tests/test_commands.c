// The `alarm` and `sleep` commands over a fake clock component (ticket 050,
// FR-1, FR-2 and FR-4).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_clock_priv.h"
#include "aka_console.h"
#include "aka_settings.h"
#include "unity.h"

static struct {
    aka_clock_alarm_t alarms[AKA_CLOCK_ALARMS];
    bool time_set;
    char reason[128];
    uint32_t minutes;
    int tracks;
    int cancels;
} fake;

static aka_console_cmd_t *commands;

void aka_console_register(aka_console_cmd_t *cmd)
{
    cmd->next = commands;
    commands = cmd;
}

esp_err_t aka_console_fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(fake.reason, sizeof(fake.reason), format, args);
    va_end(args);
    return ESP_FAIL;
}

time_t aka_clock_port_time(void)
{
    return fake.time_set ? 1793689140 : 100;
}

esp_err_t aka_clock_alarm_get(size_t index, aka_clock_alarm_t *out)
{
    *out = fake.alarms[index];
    return ESP_OK;
}

esp_err_t aka_clock_alarm_set(size_t index, const aka_clock_alarm_t *alarm)
{
    if (alarm->on && !fake.time_set) {
        return ESP_ERR_INVALID_STATE;
    }
    fake.alarms[index] = *alarm;
    return ESP_OK;
}

esp_err_t aka_clock_sleep_minutes(uint32_t minutes)
{
    fake.minutes = minutes;
    return ESP_OK;
}

esp_err_t aka_clock_sleep_track(void)
{
    fake.tracks++;
    return ESP_ERR_NOT_SUPPORTED;
}

void aka_clock_sleep_cancel(void)
{
    fake.cancels++;
}
void aka_clock_sleep_line(char *out, size_t size)
{
    snprintf(out, size, "sleep: off");
}
aka_clock_status_t aka_clock_status(void)
{
    return (aka_clock_status_t){0};
}

esp_err_t aka_settings_get_int(const char *key, int32_t *out)
{
    (void)key;
    *out = 0;
    return ESP_OK;
}

// Runs one line as the console would.
static esp_err_t run(const char *line)
{
    static char text[256];
    static char *argv[AKA_CONSOLE_ARGS_MAX + 1];
    snprintf(text, sizeof(text), "%s", line);
    int argc = 0;
    for (char *word = strtok(text, " "); word != NULL && argc < AKA_CONSOLE_ARGS_MAX;
         word = strtok(NULL, " ")) {
        argv[argc++] = word;
    }
    fake.reason[0] = '\0';
    for (const aka_console_cmd_t *cmd = commands; cmd != NULL; cmd = cmd->next) {
        if (strcmp(cmd->name, argv[0]) == 0) {
            return cmd->fn(argc, argv);
        }
    }
    TEST_FAIL_MESSAGE("no such command");
    return ESP_FAIL;
}

void setUp(void)
{
    memset(&fake, 0, sizeof(fake));
    fake.time_set = true;
    setenv("TZ", "UTC0", 1);
    tzset();
}

void tearDown(void) {}

static void test_time_not_set(void)
{
    fake.time_set = false;
    TEST_ASSERT_EQUAL(ESP_FAIL, run("alarm add 07:00 mon /sdcard/test.flac 30"));
    TEST_ASSERT_EQUAL_STRING("time not set", fake.reason);
    TEST_ASSERT_FALSE(fake.alarms[0].used);
}

static void test_add_takes_free_slots(void)
{
    for (int i = 0; i < AKA_CLOCK_ALARMS; i++) {
        TEST_ASSERT_EQUAL(ESP_OK, run("alarm add 07:00 mon-fri /sdcard/test.flac 30"));
        TEST_ASSERT_TRUE(fake.alarms[i].on);
    }
    TEST_ASSERT_EQUAL(ESP_FAIL, run("alarm add 08:00 daily last 30"));
    TEST_ASSERT_EQUAL(ESP_OK, run("alarm off 2"));
    TEST_ASSERT_FALSE(fake.alarms[1].on);
    TEST_ASSERT_EQUAL(ESP_OK, run("alarm add 08:00 daily radio:1 30"));
    TEST_ASSERT_EQUAL(8, fake.alarms[1].hour);
    TEST_ASSERT_EQUAL_STRING("radio:1", fake.alarms[1].source);
    TEST_ASSERT_EQUAL(ESP_OK, run("alarm list"));
}

static void test_bad_input(void)
{
    static const char *const BAD[] = {"alarm",
                                      "alarm add 07:00 mon last",
                                      "alarm add 25:00 mon last 30",
                                      "alarm add 07:00 xxx last 30",
                                      "alarm add 07:00 mon /tmp/x 30",
                                      "alarm add 07:00 mon last 0",
                                      "alarm add 07:00 mon last 101",
                                      "alarm off 1",
                                      "alarm off 4",
                                      "sleep 0",
                                      "sleep 181",
                                      "sleep soon",
                                      "sleep 1 2"};
    for (size_t i = 0; i < sizeof(BAD) / sizeof(BAD[0]); i++) {
        TEST_ASSERT_EQUAL_MESSAGE(ESP_FAIL, run(BAD[i]), BAD[i]);
        TEST_ASSERT_TRUE_MESSAGE(fake.reason[0] != '\0', BAD[i]);
    }
    TEST_ASSERT_FALSE(fake.alarms[0].used);
}

static void test_sleep(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, run("sleep"));
    TEST_ASSERT_EQUAL(ESP_OK, run("sleep 180"));
    TEST_ASSERT_EQUAL(180, fake.minutes);
    TEST_ASSERT_EQUAL(ESP_OK, run("sleep off"));
    TEST_ASSERT_EQUAL(1, fake.cancels);
    TEST_ASSERT_EQUAL(ESP_FAIL, run("sleep track"));
    TEST_ASSERT_EQUAL_STRING("what plays has no end of track", fake.reason);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_time_not_set);
    RUN_TEST(test_add_takes_free_slots);
    RUN_TEST(test_bad_input);
    RUN_TEST(test_sleep);
    return UNITY_END();
}
