// The `tone`, `audio` and `aswitch` console commands.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "aka_console.h"

#define TONE_USAGE "usage: tone <hz> <rate> <bits> <seconds> [l|r|both]"
#define TONE_SECONDS_MAX 3600

static bool parse_int(const char *text, int *value)
{
    char *end = NULL;
    errno = 0;
    long parsed = strtol(text, &end, 10);
    if (end == text || *end != '\0' || errno != 0 || parsed <= 0 || parsed > 1000000) {
        return false;
    }
    *value = (int)parsed;
    return true;
}

static bool parse_channels(const char *text, unsigned *channels)
{
    if (strcmp(text, "l") == 0) {
        *channels = 1u;
    } else if (strcmp(text, "r") == 0) {
        *channels = 2u;
    } else if (strcmp(text, "both") == 0) {
        *channels = 3u;
    } else {
        return false;
    }
    return true;
}

static esp_err_t started(esp_err_t err)
{
    switch (err) {
    case ESP_OK:
        return ESP_OK;
    case ESP_ERR_INVALID_STATE:
        return aka_console_fail("audio is busy");
    default:
        return aka_console_fail("%s", esp_err_to_name(err));
    }
}

static esp_err_t cmd_tone(int argc, char **argv)
{
    int hz = 0;
    int rate = 0;
    int bits = 0;
    int seconds = 0;
    unsigned channels = 3u;
    if (argc < 5 || argc > 6 || !parse_int(argv[1], &hz) || !parse_int(argv[2], &rate) ||
        !parse_int(argv[3], &bits) || !parse_int(argv[4], &seconds) ||
        seconds > TONE_SECONDS_MAX || (argc == 6 && !parse_channels(argv[5], &channels))) {
        return aka_console_fail(TONE_USAGE);
    }
    if (!audio_format_supported(rate, bits)) {
        return aka_console_fail("unsupported format rate=%d bits=%d", rate, bits);
    }
    if (hz > rate / 2) {
        return aka_console_fail("hz must be at most half the rate");
    }
    return started(audio_tone_start(hz, rate, bits, seconds, channels));
}

static esp_err_t cmd_audio(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: audio");
    }
    aka_audio_stats_t stats = {0};
    esp_err_t err = aka_audio_stats(&stats);
    if (err != ESP_OK) {
        return err;
    }
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    bool playing = audio_state.active;
    int rate = audio_state.rate;
    int bits = audio_state.bits;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    printf("audio: state=%s rate=%d bits=%d underruns=%" PRIu32 " buffered_ms=%" PRIu32 "\n",
           playing ? "playing" : "idle", rate, bits, stats.underruns, stats.buffered_ms);
    return ESP_OK;
}

static esp_err_t cmd_aswitch(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        return aka_console_fail("usage: aswitch");
    }
    return started(audio_switch_test_start());
}

AKA_CONSOLE_CMD(tone, "tone <hz> <rate> <bits> <seconds> [l|r|both]: sine at -12 dBFS", cmd_tone);
AKA_CONSOLE_CMD(audio, "audio: engine state, underruns and buffer", cmd_audio);
AKA_CONSOLE_CMD(aswitch, "aswitch: 1 s each at 44100, 96000, 192000, 48000 Hz", cmd_aswitch);
