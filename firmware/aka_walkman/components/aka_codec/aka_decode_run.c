// The work behind the `decode` command. Plain C, tested on the host.
#include <inttypes.h>
#include <math.h>
#include <string.h>

#include "aka_codec_priv.h"
#include "aka_decode_run.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"

#define PAUSE_PERIOD_US 500000
#define US_PER_MS 1000
#define SILENCE_DBFS (-200.0f)
// Squares are summed on 24 bits, so that one buffer cannot overflow 64 bits.
#define RMS_SHIFT 8
#define RMS_FULL_SCALE 8388608.0 // 2^23

typedef struct {
    double sum[AKA_CODEC_CHANNELS_MAX];
    uint32_t crc;
    uint64_t frames;
    int64_t decode_us;
} meter_t;

static void measure(meter_t *meter, const int32_t *samples, size_t frames, unsigned channels)
{
    meter->crc = esp_rom_crc32_le(meter->crc, (const uint8_t *)samples,
                                  (uint32_t)(frames * channels * sizeof(*samples)));
    for (unsigned channel = 0; channel < channels; channel++) {
        uint64_t sum = 0;
        for (size_t i = 0; i < frames; i++) {
            const int32_t sample = samples[i * channels + channel] >> RMS_SHIFT;
            sum += (uint64_t)((int64_t)sample * sample);
        }
        meter->sum[channel] += (double)sum;
    }
    meter->frames += frames;
}

static float dbfs(double sum, uint64_t frames)
{
    if (frames == 0 || sum <= 0.0) {
        return SILENCE_DBFS;
    }
    return (float)(10.0 * log10(sum / (double)frames / (RMS_FULL_SCALE * RMS_FULL_SCALE)));
}

static esp_err_t decode_all(aka_codec_t *codec, int32_t *buffer, void (*pause)(void),
                            meter_t *meter)
{
    const unsigned channels = aka_codec_info(codec)->channels;
    int64_t paused_at = esp_timer_get_time();
    for (;;) {
        size_t got = 0;
        const int64_t start = esp_timer_get_time();
        esp_err_t err = aka_codec_read(codec, buffer, AKA_DECODE_BUFFER_FRAMES, &got);
        const int64_t now = esp_timer_get_time();
        meter->decode_us += now - start;
        measure(meter, buffer, got, channels);
        if (err != ESP_OK || got == 0) {
            return err;
        }
        if (pause != NULL && now - paused_at >= PAUSE_PERIOD_US) {
            pause();
            paused_at = esp_timer_get_time();
        }
    }
}

static esp_err_t seek_to(aka_codec_t *codec, uint64_t frame, meter_t *meter)
{
    uint64_t got = 0;
    const int64_t start = esp_timer_get_time();
    esp_err_t err = aka_codec_seek(codec, frame, &got);
    meter->decode_us += esp_timer_get_time() - start;
    if (err == ESP_OK) {
        ESP_LOGI(AKA_CODEC_TAG, "seek req=%" PRIu64 " got=%" PRIu64, frame, got);
    }
    return err;
}

static void log_failure(esp_err_t err, uint64_t frames)
{
    if (err == ESP_ERR_INVALID_SIZE && frames > 0) {
        ESP_LOGE(AKA_CODEC_TAG, "truncated frames=%" PRIu64, frames);
    } else {
        ESP_LOGE(AKA_CODEC_TAG, "error %s", aka_codec_err_name(err));
    }
}

esp_err_t aka_decode_run(const char *path, uint64_t seek_frame, int32_t *buffer,
                         void (*pause)(void), aka_decode_result_t *result)
{
    meter_t meter = {0};
    aka_codec_t *codec = NULL;
    const int64_t start = esp_timer_get_time();
    esp_err_t err = aka_codec_open(path, &codec);
    meter.decode_us = esp_timer_get_time() - start;
    if (err != ESP_OK) {
        log_failure(err, 0);
        return err;
    }
    if (seek_frame != AKA_DECODE_NO_SEEK) {
        err = seek_to(codec, seek_frame, &meter);
    }
    if (err == ESP_OK) {
        err = decode_all(codec, buffer, pause, &meter);
    }
    if (err == ESP_OK) {
        const aka_codec_info_t info = *aka_codec_info(codec);
        const unsigned right = info.channels - 1; // 0 for mono
        *result = (aka_decode_result_t){
            .info = info,
            .frames = meter.frames,
            .decode_ms = (uint32_t)(meter.decode_us / US_PER_MS),
            .crc32 = meter.crc,
            .rms_l = dbfs(meter.sum[0], meter.frames),
            .rms_r = dbfs(meter.sum[right], meter.frames),
        };
    } else {
        log_failure(err, meter.frames);
    }
    aka_codec_close(codec);
    return err;
}
