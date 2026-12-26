// Read retries and clock step-down. Plain C so the host tests run it unchanged.
#include "aka_sd_priv.h"
#include "esp_log.h"

bool aka_sd_is_signal_error(esp_err_t err)
{
    // INVALID_RESPONSE is what card init reports when data comes back corrupted
    // after the clock was raised.
    return err == ESP_ERR_INVALID_CRC || err == ESP_ERR_INVALID_RESPONSE;
}

uint32_t aka_sd_lower_khz(uint32_t khz)
{
    if (khz > AKA_SD_KHZ_DEFAULT) {
        return AKA_SD_KHZ_DEFAULT;
    }
    return khz > AKA_SD_KHZ_LOW ? AKA_SD_KHZ_LOW : khz;
}

esp_err_t aka_sd_read_retry(const aka_sd_blockdev_t *dev, void *dst, uint32_t sector,
                            uint32_t count)
{
    esp_err_t err = dev->read(dev->ctx, dst, sector, count);
    for (int retry = 1; err != ESP_OK && retry <= AKA_SD_READ_RETRIES; retry++) {
        ESP_LOGW(AKA_SD_TAG, "read error rc=%s retry=%d", esp_err_to_name(err), retry);
        if (aka_sd_is_signal_error(err)) {
            dev->slow_down(dev->ctx);
        }
        err = dev->read(dev->ctx, dst, sector, count);
    }
    if (err != ESP_OK) {
        ESP_LOGE(AKA_SD_TAG, "read failed rc=%s", esp_err_to_name(err));
        aka_sd_post(AKA_EVENT_SD_ERROR, err);
        dev->gave_up(dev->ctx);
    }
    return err;
}
