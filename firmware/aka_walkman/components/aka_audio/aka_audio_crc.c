// The built-in tap of CONFIG_AKA_AUDIO_TAP: a CRC-32 (the one of zlib) over the
// bytes of every frame of one playback, from open to close or to a change of
// format, taken before the fades.
#include <inttypes.h>

#include "aka_audio_priv.h"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_AKA_AUDIO_TAP

#define CRC_POLYNOMIAL 0xEDB88320u // reflected
#define CRC_START 0xFFFFFFFFu

static const char *TAG = "audio";

static uint32_t table[256];
// Written by the feed task while active, reset and read while it is idle.
static uint32_t crc;
static uint64_t frame_count;

static void build_table(void)
{
    for (uint32_t byte = 0; byte < 256; byte++) {
        uint32_t value = byte;
        for (int bit = 0; bit < 8; bit++) {
            value = (value >> 1) ^ ((value & 1) ? CRC_POLYNOMIAL : 0);
        }
        table[byte] = value;
    }
}

void audio_crc_reset(void)
{
    if (table[1] == 0) {
        build_table();
    }
    crc = CRC_START;
    frame_count = 0;
}

void audio_crc_add(const int32_t *frames, size_t n)
{
    const uint8_t *bytes = (const uint8_t *)frames;
    for (size_t i = 0; i < n * AUDIO_FRAME_BYTES; i++) {
        crc = table[(crc ^ bytes[i]) & 0xFF] ^ (crc >> 8);
    }
    frame_count += n;
}

void audio_crc_report(void)
{
    if (frame_count == 0) {
        return; // nothing was played
    }
    ESP_LOGI(TAG, "tap_crc32=%08" PRIx32 " frames=%" PRIu64, crc ^ CRC_START, frame_count);
}

#else

void audio_crc_reset(void)
{
}

void audio_crc_add(const int32_t *frames, size_t n)
{
    (void)frames;
    (void)n;
}

void audio_crc_report(void)
{
}

#endif
