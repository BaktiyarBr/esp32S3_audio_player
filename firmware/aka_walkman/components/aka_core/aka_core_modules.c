// What aka_core itself does at boot, through its own registry.
#include "aka_core_priv.h"
#include "aka_module.h"
#include "esp_event.h"
#include "sdkconfig.h"

// The default loop must exist before any other module posts AKA_EVENT.
static esp_err_t event_loop_init(void)
{
    esp_err_t err = esp_event_loop_create_default();
    return err == ESP_ERR_INVALID_STATE ? ESP_OK : err;
}

AKA_MODULE(events, event_loop_init, 0);
AKA_MODULE(assets, aka_assets_mount, 10);
#if CONFIG_AKA_DEBUG_I2C_SCAN
AKA_MODULE(i2c_scan, aka_i2c_scan, 90);
#endif
