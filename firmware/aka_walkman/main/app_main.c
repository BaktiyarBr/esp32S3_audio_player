// Boot only. Features register themselves with AKA_MODULE in their component;
// do not add them here.
#include <inttypes.h>

#include "aka_module.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_SPIRAM
#include "esp_psram.h"
#endif

#define BYTES_PER_KB 1024
#define BYTES_PER_MB (1024 * 1024)

static const char *TAG = "aka_walkman";

static size_t psram_bytes(void)
{
#if CONFIG_SPIRAM
    return esp_psram_is_initialized() ? esp_psram_get_size() : 0;
#else
    return 0;
#endif
}

static void idle_forever(void)
{
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

static void log_system_info(void)
{
    uint32_t flash_bytes = 0;
    esp_err_t err = esp_flash_get_size(NULL, &flash_bytes);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "flash size rc=%s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "fw=%s idf=%s chip=ESP32-S3 flash=%" PRIu32 " MB psram=%u KB",
             esp_app_get_description()->version, esp_get_idf_version(),
             flash_bytes / BYTES_PER_MB, (unsigned)(psram_bytes() / BYTES_PER_KB));
}

void app_main(void)
{
    if (psram_bytes() == 0) {
        ESP_LOGE(TAG, "FATAL psram not found");
        idle_forever();
    }
    int failed_modules = aka_modules_run();
    log_system_info();
    aka_boot_report(failed_modules);
}
