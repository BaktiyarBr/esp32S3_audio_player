// The `ota` console command.
#include <stdio.h>
#include <string.h>

#include "aka_console.h"
#include "aka_ota_app.h"
#include "aka_ota_flash.h"
#include "aka_ota_put.h"
#include "esp_app_desc.h"
#include "sdkconfig.h"

#define USAGE "usage: ota sd [force]|status|recovery"

static esp_err_t run_sd(bool force)
{
    const aka_ota_result_t result = aka_ota_app_install(force);
    return result == AKA_OTA_OK ? ESP_OK
                                : aka_console_fail("%s", aka_ota_result_text(result));
}

static esp_err_t run_status(void)
{
    const int slot = aka_ota_flash_running_slot();
    printf("ota: running=%s%d version=%s trial=%d\n", slot == AKA_OTA_SLOT_NONE ? "none" : "ota_",
           slot, esp_app_get_description()->version, (int)aka_ota_flash_on_trial());
    return ESP_OK;
}

static esp_err_t run_recovery(void)
{
    const esp_err_t err = aka_ota_app_recovery();
    if (err == ESP_ERR_INVALID_STATE) {
        return aka_console_fail("%s", aka_ota_result_text(AKA_OTA_UNCONFIRMED));
    }
    if (err == ESP_ERR_NOT_FOUND) {
        return aka_console_fail("no recovery app in the factory partition");
    }
    return err == ESP_OK ? ESP_OK : aka_console_fail("recovery: %s", esp_err_to_name(err));
}

static esp_err_t cmd_ota(int argc, char **argv)
{
#if CONFIG_AKA_OTA_SERIAL_PUT
    // Test builds only (aka_ota_put.h).
    if (argc >= 3 && strcmp(argv[1], "put") == 0) {
        return aka_ota_put_command(argc - 2, argv + 2);
    }
#endif
    if (argc == 3 && strcmp(argv[1], "sd") == 0 && strcmp(argv[2], "force") == 0) {
        return run_sd(true);
    }
    if (argc == 2) {
        if (strcmp(argv[1], "sd") == 0) {
            return run_sd(false);
        }
        if (strcmp(argv[1], "status") == 0) {
            return run_status();
        }
        if (strcmp(argv[1], "recovery") == 0) {
            return run_recovery();
        }
    }
    return aka_console_fail(USAGE);
}

AKA_CONSOLE_CMD(ota, "firmware update: sd [force], status, recovery", cmd_ota);
