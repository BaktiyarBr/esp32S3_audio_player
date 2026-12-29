#include <inttypes.h>

#include "aka_audio.h"
#include "aka_uac_port.h"
#include "esp_log.h"

#define TAG "usb"
#define CHANNELS 2
#define WRITE_TIMEOUT_MS 100

static esp_err_t port_open(void *ctx, uint32_t rate, uint8_t bits)
{
    (void)ctx;
    const esp_err_t err = aka_audio_open((int)rate, bits, CHANNELS, 0);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "uac rate=%" PRIu32 " bits=%u", rate, (unsigned)bits);
    } else {
        ESP_LOGW(TAG, "uac open rate=%" PRIu32 " rc=%s", rate, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t port_pause(void *ctx, bool pause)
{
    (void)ctx;
    const esp_err_t err = aka_audio_pause(pause);
    // ESP_ERR_INVALID_STATE: someone else closed it; the next write says so.
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "uac pause rc=%s", esp_err_to_name(err));
    }
    return err;
}

static esp_err_t port_write(void *ctx, const int32_t *frames, size_t n)
{
    (void)ctx;
    return aka_audio_write(frames, n, WRITE_TIMEOUT_MS);
}

static void port_close(void *ctx)
{
    (void)ctx;
    const esp_err_t err = aka_audio_close(); // plays what is left, fading out
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "uac close rc=%s", esp_err_to_name(err));
    }
}

static void port_played(void *ctx, uint64_t *frames, uint32_t *underruns)
{
    (void)ctx;
    aka_audio_stats_t stats = {0};
    (void)aka_audio_stats(&stats);
    *frames = stats.frames_out;
    *underruns = stats.underruns;
}

static const aka_uac_port_t PORT = {
    .open = port_open,
    .pause = port_pause,
    .write = port_write,
    .close = port_close,
    .played = port_played,
};

const aka_uac_port_t *aka_uac_engine_port(void)
{
    return &PORT;
}
