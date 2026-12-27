// help, version, status and reboot.
#include <inttypes.h>
#include <stdio.h>

#include "aka_console_priv.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define US_PER_S 1000000

static bool restart_requested;

bool aka_console_restart_requested(void)
{
    return restart_requested;
}

static esp_err_t cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    for (const aka_console_cmd_t *cmd = aka_console_commands(); cmd != NULL; cmd = cmd->next) {
        printf("%-10s %s\n", cmd->name, cmd->help);
    }
    return ESP_OK;
}

static esp_err_t cmd_version(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("version: fw=%s idf=%s\n", esp_app_get_description()->version,
           esp_get_idf_version());
    return ESP_OK;
}

static esp_err_t cmd_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    // The largest block says whether a driver or a task stack can still be had.
    printf("status: uptime_s=%" PRId64 " heap_int_free=%" PRIu32 " heap_psram_free=%u tasks=%u"
           " heap_int_largest=%u\n",
           esp_timer_get_time() / US_PER_S, esp_get_free_internal_heap_size(),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)uxTaskGetNumberOfTasks(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    return ESP_OK;
}

// The console task restarts after the result line is out.
static esp_err_t cmd_reboot(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    restart_requested = true;
    return ESP_OK;
}

AKA_CONSOLE_CMD(help, "list the commands", cmd_help);
AKA_CONSOLE_CMD(version, "firmware and ESP-IDF version", cmd_version);
AKA_CONSOLE_CMD(status, "uptime, free heap and task count", cmd_status);
AKA_CONSOLE_CMD(reboot, "restart the player", cmd_reboot);
