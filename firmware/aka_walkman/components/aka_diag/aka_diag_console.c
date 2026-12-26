// The `selftest`, `sysinfo` and `crash` console commands.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_diag_priv.h"
#include "aka_sd.h"
#include "sdkconfig.h"

#if CONFIG_AKA_CRASH_TEST
#include "aka_ui.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define CRASH_USAGE "usage: crash list|test|hang|clear"
#else
#define CRASH_USAGE "usage: crash list"
#endif

#define LINE_BYTES 160

static esp_err_t cmd_selftest(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: selftest");
    }
    aka_diag_selftest_show();
    return ESP_OK;
}

static esp_err_t cmd_sysinfo(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: sysinfo");
    }
    aka_diag_sysinfo_t info;
    aka_diag_port_sysinfo(&info);
    char line[LINE_BYTES];
    for (int i = 0; aka_diag_sysinfo_line(&info, i, line, sizeof(line)); i++) {
        printf("%s\n", line);
    }
    return ESP_OK;
}

static esp_err_t list_crashes(void)
{
    if (aka_diag_coredump_pending()) {
        printf("crash: a summary is waiting in flash\n");
    }
    if (!aka_sd_is_mounted()) {
        return aka_console_fail("no card");
    }
    uint32_t numbers[AKA_DIAG_CRASH_KEEP];
    const size_t count = aka_diag_crash_numbers(AKA_DIAG_CRASH_DIR, numbers, AKA_DIAG_CRASH_KEEP);
    for (size_t i = 0; i < count; i++) {
        char reason[AKA_DIAG_REASON_BYTES];
        aka_diag_crash_reason(AKA_DIAG_CRASH_DIR, numbers[i], reason, sizeof(reason));
        printf("crash: crash-%" PRIu32 ".txt %s\n", numbers[i], reason);
    }
    printf("crash: files=%u dir=" AKA_DIAG_CRASH_DIR "\n", (unsigned)count);
    return ESP_OK;
}

#if CONFIG_AKA_CRASH_TEST

// A screen whose drawing never ends: the UI task hangs in it.
static void draw_hang(void)
{
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

static const aka_screen_ops_t HANG_OPS = {.draw = draw_hang};

AKA_SCREEN(crashhang, HANG_OPS);

// The address comes from a volatile, so that the compiler cannot see that it is
// NULL and make a trap of it.
static void read_null(void)
{
    static volatile uintptr_t address;
    (void)*(volatile uint32_t *)address;
}

static esp_err_t run_test_command(const char *name)
{
    if (strcmp(name, "test") == 0) {
        printf("crash: dereferencing NULL\n");
        fflush(stdout);
        read_null();
        return ESP_OK;
    }
    if (strcmp(name, "hang") == 0) {
        printf("crash: blocking the ui task\n");
        return aka_ui_show("crashhang");
    }
    if (strcmp(name, "clear") == 0) {
        printf("crash: removed=%u\n", (unsigned)aka_diag_crash_clear(AKA_DIAG_CRASH_DIR));
        return ESP_OK;
    }
    return aka_console_fail(CRASH_USAGE);
}

#else

static esp_err_t run_test_command(const char *name)
{
    (void)name;
    return aka_console_fail(CRASH_USAGE);
}

#endif

static esp_err_t cmd_crash(int argc, char **argv)
{
    if (argc != 2) {
        return aka_console_fail(CRASH_USAGE);
    }
    return strcmp(argv[1], "list") == 0 ? list_crashes() : run_test_command(argv[1]);
}

AKA_CONSOLE_CMD(selftest, "check the card, DAC, battery, display and PSRAM", cmd_selftest);
AKA_CONSOLE_CMD(sysinfo, "firmware, card, battery, chip and DAC information", cmd_sysinfo);
#if CONFIG_AKA_CRASH_TEST
AKA_CONSOLE_CMD(crash, "crash list|test|hang|clear: crash files and test crashes", cmd_crash);
#else
AKA_CONSOLE_CMD(crash, "crash list: the crash files on the card", cmd_crash);
#endif
