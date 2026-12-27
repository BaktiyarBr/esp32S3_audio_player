// The `settings` console command. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_settings.h"

#define USAGE "usage: settings get <key> | set <key> <value> | list | reset"

static esp_err_t fail(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return ESP_OK;
    case ESP_ERR_NOT_FOUND: return aka_console_fail("unknown key");
    case ESP_ERR_INVALID_ARG: return aka_console_fail("out of range");
    default: return aka_console_fail("nvs error: %s", esp_err_to_name(err));
    }
}

static esp_err_t print(const char *key)
{
    static char value[AKA_SETTING_TEXT_MAX]; // commands run one at a time
    const esp_err_t err = aka_settings_show(key, value, sizeof(value));
    if (err == ESP_OK) {
        printf("settings: %s=%s\n", key, value);
    }
    return err;
}

static esp_err_t run_list(void)
{
    for (const char *key = aka_settings_next_key(NULL); key != NULL;
         key = aka_settings_next_key(key)) {
        const esp_err_t err = print(key);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

static esp_err_t run_reset(void)
{
    esp_err_t err = aka_settings_reset();
    if (err == ESP_OK) {
        err = aka_settings_reboot();
    }
    return err == ESP_OK ? ESP_OK : aka_console_fail("reset failed: %s", esp_err_to_name(err));
}

static esp_err_t cmd_settings(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "get") == 0) {
        return fail(print(argv[2]));
    }
    if (argc == 4 && strcmp(argv[1], "set") == 0) {
        const esp_err_t err = aka_settings_set_text(argv[2], argv[3]);
        return err == ESP_OK ? fail(print(argv[2])) : fail(err);
    }
    if (argc == 2 && strcmp(argv[1], "list") == 0) {
        return fail(run_list());
    }
    if (argc == 2 && strcmp(argv[1], "reset") == 0) {
        return run_reset();
    }
    return aka_console_fail(USAGE);
}

AKA_CONSOLE_CMD(settings, "settings get <key> | set <key> <value> | list | reset",
                cmd_settings);
