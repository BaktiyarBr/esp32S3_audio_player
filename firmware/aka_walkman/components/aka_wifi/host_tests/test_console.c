// The `wifi` and `time` commands: what they print, and that no password is in
// it. The Wi-Fi task is this test: messages go straight to the core.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "aka_console.h"
#include "fake_wifi.h"
#include "unity.h"

static const aka_console_cmd_t *commands[4];
static int command_count;
static char reason[64];
static char output[1024];
static bool refuse; // what the network answers while `wifi connect` waits

void aka_console_register(aka_console_cmd_t *cmd)
{
    commands[command_count++] = cmd;
}

esp_err_t aka_console_fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(reason, sizeof(reason), format, args);
    va_end(args);
    return ESP_FAIL;
}

void __real_aka_console_out_input(const char *typed, const char *added)
{
    (void)typed;
    (void)added;
}

esp_err_t aka_wifi_send(const aka_wifi_msg_t *msg)
{
    aka_wifi_core_handle(msg, fake_now);
    return ESP_OK;
}

// While the command waits, the radio does its part.
void aka_wifi_port_sleep(uint32_t ms)
{
    static int step;
    fake_now += ms;
    if (step++ % 2 == 0) {
        fake_scanned();
    } else if (refuse) {
        fake_refused();
    } else {
        fake_joined();
        fake.synced = true;
    }
}

void setUp(void)
{
    fake_reset();
    reason[0] = '\0';
    refuse = false;
}

void tearDown(void) {}

// Runs a command and keeps what it printed.
static esp_err_t run(const char *name, int argc, char **argv)
{
    const aka_console_cmd_t *cmd = NULL;
    for (int i = 0; i < command_count; i++) {
        cmd = strcmp(commands[i]->name, name) == 0 ? commands[i] : cmd;
    }
    TEST_ASSERT_NOT_NULL(cmd);
    fflush(stdout);
    const int saved = dup(1);
    FILE *file = tmpfile();
    TEST_ASSERT_NOT_NULL(file);
    dup2(fileno(file), 1);
    const esp_err_t err = cmd->fn(argc, argv);
    fflush(stdout);
    dup2(saved, 1);
    close(saved);
    rewind(file);
    const size_t length = fread(output, 1, sizeof(output) - 1, file);
    output[length] = '\0';
    fclose(file);
    return err;
}

static esp_err_t wifi(const char *verb, const char *first, const char *second)
{
    char *argv[] = {"wifi", (char *)verb, (char *)first, (char *)second, NULL};
    const int argc = second != NULL ? 4 : (first != NULL ? 3 : 2);
    return run("wifi", argc, argv);
}

static void test_add_and_list_show_names_only(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, wifi("add", "home", "topsecret1"));
    TEST_ASSERT_EQUAL_STRING("wifi: saved ssid=home\n", output);
    TEST_ASSERT_EQUAL(ESP_OK, wifi("list", NULL, NULL));
    TEST_ASSERT_EQUAL_STRING("wifi: net=1 ssid=home\n", output);
}

static void test_a_long_password_is_rejected(void)
{
    const char *const long_one =
        "1234567890123456789012345678901234567890123456789012345678901234";
    TEST_ASSERT_EQUAL(ESP_FAIL, wifi("add", "home", long_one));
    TEST_ASSERT_EQUAL_STRING("password too long", reason);
    TEST_ASSERT_EQUAL_STRING("", output);
}

static void test_connect_waits_and_status_and_time_tell(void)
{
    wifi("add", "home", "topsecret1");
    fake_in_reach("home", NULL);
    TEST_ASSERT_EQUAL(ESP_OK, wifi("connect", NULL, NULL));
    TEST_ASSERT_EQUAL(ESP_OK, wifi("status", NULL, NULL));
    TEST_ASSERT_EQUAL_STRING("wifi: state=up ssid=home ip=192.168.1.42 rssi=-50\n", output);
    char *argv[] = {"time", NULL};
    TEST_ASSERT_EQUAL(ESP_OK, run("time", 1, argv));
    TEST_ASSERT_EQUAL_STRING("time: 2026-12-27T12:00:00Z synced=1\n", output);
    TEST_ASSERT_EQUAL(ESP_OK, wifi("off", NULL, NULL));
    wifi("status", NULL, NULL);
    TEST_ASSERT_EQUAL_STRING("wifi: state=off ssid= ip=0.0.0.0 rssi=0\n", output);
}

static void test_connect_reports_why_not(void)
{
    TEST_ASSERT_EQUAL(ESP_FAIL, wifi("connect", NULL, NULL));
    TEST_ASSERT_EQUAL_STRING("no saved network", reason);
    wifi("add", "home", "wrongpass");
    fake_in_reach("home", NULL);
    refuse = true;
    TEST_ASSERT_EQUAL(ESP_FAIL, wifi("connect", NULL, NULL));
    TEST_ASSERT_EQUAL_STRING("auth failed", reason);
}

static void test_forget_and_usage(void)
{
    wifi("add", "home", "topsecret1");
    TEST_ASSERT_EQUAL(ESP_FAIL, wifi("forget", "2", NULL));
    TEST_ASSERT_EQUAL_STRING("no such network", reason);
    TEST_ASSERT_EQUAL(ESP_FAIL, wifi("forget", "x", NULL));
    TEST_ASSERT_EQUAL(ESP_OK, wifi("forget", "1", NULL));
    wifi("list", NULL, NULL);
    TEST_ASSERT_EQUAL_STRING("wifi: no saved network\n", output);
    TEST_ASSERT_EQUAL(ESP_OK, wifi("forget", "all", NULL));
    TEST_ASSERT_EQUAL(ESP_FAIL, wifi("join", NULL, NULL));
    TEST_ASSERT_NOT_NULL(strstr(reason, "usage: wifi"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_add_and_list_show_names_only);
    RUN_TEST(test_a_long_password_is_rejected);
    RUN_TEST(test_connect_waits_and_status_and_time_tell);
    RUN_TEST(test_connect_reports_why_not);
    RUN_TEST(test_forget_and_usage);
    return UNITY_END();
}
