// The `ble` console command.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_ble.h"
#include "aka_console.h"

#define USAGE "usage: ble on | off | list | forget <n|all>"

static esp_err_t run_set(bool on)
{
    const esp_err_t err = aka_ble_set(on);
    switch (err) {
    case ESP_OK: return ESP_OK;
    case ESP_ERR_NO_MEM: return aka_console_fail("no memory");
    case ESP_ERR_INVALID_STATE: return aka_console_fail("an update is being installed");
    default: return aka_console_fail("%s", esp_err_to_name(err));
    }
}

static esp_err_t run_list(void)
{
    aka_ble_addr_t bonds[AKA_BLE_BONDS_MAX];
    const int count = aka_ble_bonds(bonds, AKA_BLE_BONDS_MAX);
    if (count == 0) {
        printf("ble: no bonds\n");
    }
    for (int i = 0; i < count; i++) {
        char text[AKA_BLE_ADDR_TEXT_BYTES];
        aka_ble_addr_format(&bonds[i], text);
        printf("ble: bond %d %s\n", i + 1, text);
    }
    return ESP_OK;
}

// `number` as `ble list` prints it.
static esp_err_t run_forget(const char *number)
{
    if (strcmp(number, "all") == 0) {
        const esp_err_t err = aka_ble_forget_all();
        return err == ESP_OK ? ESP_OK : aka_console_fail("%s", esp_err_to_name(err));
    }
    aka_ble_addr_t bonds[AKA_BLE_BONDS_MAX];
    const int count = aka_ble_bonds(bonds, AKA_BLE_BONDS_MAX);
    char *end = NULL;
    errno = 0;
    const long n = strtol(number, &end, 10);
    if (end == number || *end != '\0' || errno != 0 || n < 1 || n > count) {
        return aka_console_fail("no bond %s", number);
    }
    const esp_err_t err = aka_ble_forget(&bonds[n - 1]);
    return err == ESP_OK ? ESP_OK : aka_console_fail("%s", esp_err_to_name(err));
}

static esp_err_t cmd_ble(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "on") == 0) {
        return run_set(true);
    }
    if (argc == 2 && strcmp(argv[1], "off") == 0) {
        return run_set(false);
    }
    if (argc == 2 && strcmp(argv[1], "list") == 0) {
        return run_list();
    }
    if (argc == 3 && strcmp(argv[1], "forget") == 0) {
        return run_forget(argv[2]);
    }
    return aka_console_fail(USAGE);
}

AKA_CONSOLE_CMD(ble, "Bluetooth: on, off, paired devices", cmd_ble);
