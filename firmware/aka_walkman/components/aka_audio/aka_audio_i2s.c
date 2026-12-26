// The default sink: the CS43131, which is the I2S clock master, fed by the
// ESP32-S3 as slave. Mute, reconfigure, wait and unmute on the way in; mute on
// the way out. The fades around it are the engine's.
#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "esp_log.h"

#define SETTLE_MS 10 // after a format change and after a mute

static const char *TAG = "audio";

static bool bitperfect_stream; // set while the output is stopped

void audio_i2s_set_bitperfect(bool bitperfect)
{
    bitperfect_stream = bitperfect;
}

static esp_err_t open_output(void *ctx, int rate, int bits)
{
    (void)ctx;
    esp_err_t err = aka_audio_port_dac_mute(true);
    if (err == ESP_OK) {
        err = aka_audio_port_dac_format(rate, bits);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "dac rate=%d bits=%d rc=%s", rate, bits, esp_err_to_name(err));
        return err;
    }
    err = aka_audio_port_i2s_open(rate, bits);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s open rc=%s", esp_err_to_name(err));
        return err;
    }
    aka_audio_port_delay_ms(SETTLE_MS);
    err = aka_audio_port_dac_mute(false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "dac unmute rc=%s", esp_err_to_name(err));
        aka_audio_port_i2s_close();
    }
    return err;
}

static esp_err_t write_output(void *ctx, const int32_t *frames, size_t n, size_t *written,
                              uint32_t timeout_ms)
{
    (void)ctx;
    return aka_audio_port_i2s_write(frames, n, written, timeout_ms);
}

static void close_output(void *ctx)
{
    (void)ctx;
    esp_err_t err = aka_audio_port_dac_mute(true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "dac mute rc=%s", esp_err_to_name(err));
    }
    // A bit-perfect stream has no fade: the DAC's mute ramp is the fade, and it
    // needs the clocks and data a moment longer.
    aka_audio_port_delay_ms(bitperfect_stream ? 2 * SETTLE_MS : SETTLE_MS);
    aka_audio_port_i2s_close();
}

const aka_audio_sink_t audio_i2s_sink = {
    .open = open_output,
    .write = write_output,
    .close = close_output,
};
