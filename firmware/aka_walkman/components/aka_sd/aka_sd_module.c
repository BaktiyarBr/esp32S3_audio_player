// Boot wiring. Two modules so that the log shows how long the mount took: the
// time from "core: module aka_sd init" to "sd: mounted".
#include "aka_module.h"
#include "aka_sd.h"
#include "aka_sd_idf.h"
#include "aka_sd_port.h"
#include "sdkconfig.h"

static esp_err_t sd_setup(void)
{
    aka_sd_port_lock();
    esp_err_t err = aka_sd_idf_setup();
    aka_sd_port_unlock();
    return err;
}

static esp_err_t sd_boot_mount(void)
{
    esp_err_t err = aka_sd_mount();
    // A missing or foreign card is no fault of the firmware.
    if (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_NOT_SUPPORTED) {
        return ESP_OK;
    }
#if CONFIG_AKA_SD_BENCH_AT_BOOT
    if (err == ESP_OK) {
        (void)aka_sd_bench(); // logs its own failure
    }
#endif
    return err;
}

AKA_MODULE(aka_sd, sd_setup, 100);
AKA_MODULE(aka_sd_mount, sd_boot_mount, 100);
