#include <inttypes.h>
#include <stdatomic.h>

#include "aka_msc_session.h"
#include "esp_log.h"
#include "sdkconfig.h"

#define TAG AKA_MSC_TAG
#define SECTORS_PER_MB 2048u

static atomic_bool owns_card;

bool aka_msc_session_owns_card(void)
{
    return atomic_load(&owns_card);
}

static void give_back(const aka_msc_port_t *port)
{
    atomic_store(&owns_card, false);
    port->return_card();
    port->show(false);
}

esp_err_t aka_msc_session_stop(const aka_msc_port_t *port)
{
    if (!atomic_load(&owns_card)) {
        return ESP_OK;
    }
    if (!port->stop_usb()) {
        ESP_LOGE(TAG, "msc did not stop, the card stays with the computer");
        return ESP_ERR_TIMEOUT;
    }
    port->close_card();
    give_back(port);
    ESP_LOGI(TAG, "msc stopped");
    return ESP_OK;
}

// The drive is shown to the computer; on failure nothing is left of it.
static esp_err_t present(const aka_msc_port_t *port, uint32_t *sectors)
{
    esp_err_t err = port->open_card(sectors);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s rc=%s", err == ESP_ERR_NOT_FOUND ? "no card" : "card",
                 esp_err_to_name(err));
        return err;
    }
    err = port->start_usb(*sectors);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "msc start rc=%s", esp_err_to_name(err));
        port->close_card();
    }
    return err;
}

esp_err_t aka_msc_session_start(const aka_msc_port_t *port)
{
#ifndef CONFIG_AKA_USB_AVAILABLE
    (void)port;
    (void)present;
    ESP_LOGE(TAG, "msc unavailable: no USB data wiring to the S3, see docs/usb-feasibility.md");
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (atomic_load(&owns_card) && aka_msc_session_stop(port) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    atomic_store(&owns_card, true);
    port->stop_player();
    esp_err_t err = port->release_card();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "card busy, not handed over rc=%s", esp_err_to_name(err));
        give_back(port);
        return err;
    }
    port->show(true);
    uint32_t sectors = 0;
    err = present(port, &sectors);
    if (err != ESP_OK) {
        give_back(port);
        return err;
    }
    ESP_LOGI(TAG, "msc ready size_mb=%" PRIu32, sectors / SECTORS_PER_MB);
    return ESP_OK;
#endif
}
