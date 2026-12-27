// ESP-IDF 6.1 gives SHA and AES one DMA channel, and its driver for it
// (esp_crypto_shared_gdma.c) counts on gdma_connect() to reset the sending
// side. gdma_connect() only selects the peripheral. The channel is taken at the
// first use of SHA after a start: if audio output has just given it back,
// samples are still in its FIFO, they go into the hash ahead of the data, and a
// good update is refused as "signature invalid". CMakeLists.txt sends
// gdma_connect() through here, which does the missing reset. It goes when
// ESP-IDF does the reset itself.
#include "esp_log.h"
#include "esp_private/gdma.h"
#include "hal/gdma_channel.h"

static const char *TAG = "ota";

esp_err_t __real_gdma_connect(gdma_channel_handle_t channel, gdma_trigger_t trigger);
esp_err_t __wrap_gdma_connect(gdma_channel_handle_t channel, gdma_trigger_t trigger);

esp_err_t __wrap_gdma_connect(gdma_channel_handle_t channel, gdma_trigger_t trigger)
{
    // These two only ever connect with the channel at rest, under their lock.
    if (trigger.instance_id == SOC_GDMA_TRIG_PERIPH_SHA0 ||
        trigger.instance_id == SOC_GDMA_TRIG_PERIPH_AES0) {
        const esp_err_t err = gdma_reset(channel);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "crypto dma reset rc=%s", esp_err_to_name(err));
        }
    }
    return __real_gdma_connect(channel, trigger);
}
