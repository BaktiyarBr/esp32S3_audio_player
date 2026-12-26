// The tone generator and the rate switch test behind the `tone` and `aswitch`
// console commands. Both use the public API from their own task.
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>

#include "aka_audio_port.h"
#include "aka_audio_priv.h"
#include "esp_log.h"

#define AMPLITUDE_DBFS (-12.0f)
#define FULL_SCALE 2147483647.0f
#define TWO_PI 6.28318530717958647692f
#define TONE_FRAMES 480
#define WRITE_TIMEOUT_MS 5000
#define SWITCH_HZ 1000
#define SWITCH_BITS 24
#define CHANNEL_BOTH 3u
#define SWITCH_COUNT 4

static const int SWITCH_RATES[SWITCH_COUNT] = {44100, 96000, 192000, 48000};

static const char *TAG = "audio";

typedef struct {
    int hz;
    int rate;
    int bits;
    int seconds;
    unsigned channels;
} tone_t;

static bool busy; // one job at a time; under the state lock
static tone_t job;
static int32_t buffer[TONE_FRAMES * AKA_AUDIO_CHANNELS];

void audio_tone_fill(int32_t *frames, size_t n, uint64_t first, int hz, int rate, unsigned channels)
{
    const float amplitude = powf(10.0f, AMPLITUDE_DBFS / 20.0f) * FULL_SCALE;
    // The phase counts in 1/rate of a period: exact, so it never drifts.
    uint32_t phase = (uint32_t)((first % (uint64_t)rate) * (uint64_t)hz % (uint64_t)rate);
    const uint32_t period = (uint32_t)rate;
    for (size_t i = 0; i < n; i++) {
        int32_t sample = (int32_t)(amplitude * sinf(TWO_PI * (float)phase / (float)rate));
        frames[i * AKA_AUDIO_CHANNELS] = (channels & 1u) ? sample : 0;
        frames[i * AKA_AUDIO_CHANNELS + 1] = (channels & 2u) ? sample : 0;
        phase += (uint32_t)hz; // hz is at most half the rate
        phase = phase >= period ? phase - period : phase;
    }
}

// Writes the whole tone into the open stream.
static esp_err_t write_tone(const tone_t *tone)
{
    esp_err_t err = ESP_OK;
    uint64_t total = (uint64_t)tone->rate * (uint64_t)tone->seconds;
    for (uint64_t done = 0; err == ESP_OK && done < total; done += TONE_FRAMES) {
        size_t n = total - done < TONE_FRAMES ? (size_t)(total - done) : TONE_FRAMES;
        audio_tone_fill(buffer, n, done, tone->hz, tone->rate, tone->channels);
        err = aka_audio_write(buffer, n, WRITE_TIMEOUT_MS);
    }
    return err;
}

static void finish_job(void)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    busy = false;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
}

static void run_tone(void *arg)
{
    const tone_t *tone = arg;
    aka_audio_stats_t before = {0};
    aka_audio_stats_t after = {0};
    (void)aka_audio_stats(&before); // cannot fail with a valid pointer
    esp_err_t err = aka_audio_open(tone->rate, tone->bits, AKA_AUDIO_CHANNELS, 0);
    if (err == ESP_OK) {
        err = write_tone(tone);
    }
    esp_err_t closed = aka_audio_close();
    (void)aka_audio_stats(&after);
    if (err != ESP_OK || closed != ESP_OK) {
        ESP_LOGE(TAG, "tone failed rc=%s", esp_err_to_name(err != ESP_OK ? err : closed));
    }
    ESP_LOGI(TAG, "tone done frames=%" PRIu64 " underruns=%" PRIu32,
             after.frames_out - before.frames_out, after.underruns - before.underruns);
    finish_job();
}

// The verdict on the switch to SWITCH_RATES[i], once that second has played:
// `from` was taken before it and `to` after it.
static void report_switch(size_t i, const aka_audio_stats_t *from, const aka_audio_stats_t *to)
{
    bool ok = to->frames_out - from->frames_out == (uint64_t)SWITCH_RATES[i] &&
              to->underruns == from->underruns;
    ESP_LOGI(TAG, "switch %d->%d %s", SWITCH_RATES[i - 1], SWITCH_RATES[i], ok ? "ok" : "failed");
}

// One second at each rate. The open() for the next rate (or the final close)
// plays the last one out, so the stats in between belong to one rate.
static void run_switch_test(void *arg)
{
    (void)arg;
    aka_audio_stats_t marks[SWITCH_COUNT + 1] = {0};
    esp_err_t err = ESP_OK;
    size_t i = 0;
    for (; i < SWITCH_COUNT && err == ESP_OK; i++) {
        const tone_t tone = {SWITCH_HZ, SWITCH_RATES[i], SWITCH_BITS, 1, CHANNEL_BOTH};
        err = aka_audio_open(tone.rate, tone.bits, AKA_AUDIO_CHANNELS, 0);
        (void)aka_audio_stats(&marks[i]); // cannot fail with a valid pointer
        if (i >= 2) {
            report_switch(i - 1, &marks[i - 1], &marks[i]);
        }
        if (err == ESP_OK) {
            err = write_tone(&tone);
        }
    }
    size_t last = i - 1;
    esp_err_t closed = aka_audio_close();
    (void)aka_audio_stats(&marks[i]);
    if (err == ESP_OK && closed == ESP_OK) {
        report_switch(last, &marks[last], &marks[i]);
    } else {
        ESP_LOGE(TAG, "switch test failed rate=%d rc=%s", SWITCH_RATES[last],
                 esp_err_to_name(err != ESP_OK ? err : closed));
    }
    finish_job();
}

static esp_err_t start_job(void (*fn)(void *), const tone_t *tone)
{
    aka_audio_port_lock(AKA_AUDIO_LOCK_STATE);
    bool taken = busy || audio_state.open;
    busy = busy || !taken;
    aka_audio_port_unlock(AKA_AUDIO_LOCK_STATE);
    if (taken) {
        return ESP_ERR_INVALID_STATE;
    }
    job = *tone;
    esp_err_t err = aka_audio_port_spawn(fn, &job);
    if (err != ESP_OK) {
        finish_job();
    }
    return err;
}

esp_err_t audio_tone_start(int hz, int rate, int bits, int seconds, unsigned channels)
{
    const tone_t tone = {hz, rate, bits, seconds, channels};
    return start_job(run_tone, &tone);
}

esp_err_t audio_switch_test_start(void)
{
    const tone_t none = {0};
    return start_job(run_switch_test, &none);
}
