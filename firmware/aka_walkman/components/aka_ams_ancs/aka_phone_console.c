// `ble ams on | off | like | dislike`. The `ble` command is aka_ble's and the
// console has no way to add to one, so the linker sends its registration
// through here (CMakeLists.txt): "ams" is handled here, the rest as before.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_phone_priv.h"

#define USAGE "usage: ble ams [on | off | like | dislike]"

static aka_console_fn ble_command; // aka_ble's

static esp_err_t run_rate(aka_ams_command_t command)
{
    switch (aka_phone_link_command(command, 1)) {
    case ESP_OK: return ESP_OK;
    case ESP_ERR_NOT_SUPPORTED: return aka_console_fail("the iPhone does not offer that");
    default: return aka_console_fail("no iPhone");
    }
}

static esp_err_t run_ams(int argc, char **argv)
{
    if (argc == 2) {
        printf("ble: ams %s\n", aka_phone_enabled() ? "on" : "off");
        return ESP_OK;
    }
    if (argc == 3 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0)) {
        const esp_err_t err = aka_phone_enable(strcmp(argv[2], "on") == 0);
        return err == ESP_OK ? ESP_OK : aka_console_fail("%s", esp_err_to_name(err));
    }
    if (argc == 3 && strcmp(argv[2], "like") == 0) {
        return run_rate(AKA_AMS_CMD_LIKE);
    }
    if (argc == 3 && strcmp(argv[2], "dislike") == 0) {
        return run_rate(AKA_AMS_CMD_DISLIKE);
    }
    return aka_console_fail(USAGE);
}

static esp_err_t cmd_ble(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "ams") == 0) {
        return run_ams(argc, argv);
    }
    return ble_command(argc, argv);
}

bool aka_phone_console_hooked(void)
{
    return ble_command != NULL;
}

void __real_aka_console_register(aka_console_cmd_t *cmd);
void __wrap_aka_console_register(aka_console_cmd_t *cmd);

// Called by constructors, before any task.
void __wrap_aka_console_register(aka_console_cmd_t *cmd)
{
    if (strcmp(cmd->name, "ble") == 0) {
        ble_command = cmd->fn;
        cmd->fn = cmd_ble;
        cmd->help = "Bluetooth: on, off, paired devices, ams";
    }
    __real_aka_console_register(cmd);
}
