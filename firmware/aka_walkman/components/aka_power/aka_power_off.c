// Safe shutdown: the handlers first, then the hard cut. Plain C, tested on the
// host.
#include "aka_power_priv.h"
#include "aka_shutdown.h"
#include "esp_log.h"

// Shared by all shutdown handlers.
#define SHUTDOWN_TIMEOUT_MS 2000

static const char *TAG = "power";

esp_err_t aka_power_off(bool dry_run)
{
    aka_shutdown_run(SHUTDOWN_TIMEOUT_MS);
    if (dry_run) {
        ESP_LOGI(TAG, "shutdown sequence done (dry)");
        return ESP_OK;
    }
    ESP_LOGI(TAG, "KILL asserted");
    return aka_power_port_cut();
}
