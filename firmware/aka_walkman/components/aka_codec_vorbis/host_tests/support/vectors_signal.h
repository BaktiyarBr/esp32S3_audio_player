// The signals that make_vectors.py encodes, and the helpers of the tests.
#pragma once

#include <math.h>
#include <string.h>

#include "aka_codec.h"
#include "esp_heap_caps.h"
#include "host_log.h"
#include "mem_src.h"
#include "unity.h"
#include "vectors.h"

#define FRAMES_MAX 40000

static int32_t out[FRAMES_MAX * 2];
static __attribute__((unused)) int32_t again[FRAMES_MAX * 2];

static int16_t triangle(int i, int period, int step, int offset)
{
    const int x = i % period;
    return (int16_t)((x < period - x ? x : period - x) * step - offset);
}

static inline int32_t left_at(int i)
{
    return (int32_t)triangle(i, 100, 320, 8000) * 65536;
}

static inline int32_t right_at(int i)
{
    return (int32_t)triangle(i, 64, 250, 4000) * 65536;
}

static inline bool logged(const char *text)
{
    return strstr(aka_host_log_text(), text) != NULL;
}

static inline aka_codec_t *opened(const uint8_t *data, size_t len, const char *hint)
{
    aka_codec_t *codec = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_codec_open_src(memory(data, len, true), hint, &codec));
    return codec;
}

// Everything that is left, in reads of `step` frames; *err says how it ended.
static inline size_t drain(aka_codec_t *codec, int32_t *into, size_t step, esp_err_t *err)
{
    size_t frames = 0;
    for (;;) {
        size_t got = 0;
        const size_t room = FRAMES_MAX - frames;
        *err = aka_codec_read(codec, into + 2 * frames, step < room ? step : room, &got);
        frames += got;
        if (*err != ESP_OK || got == 0) {
            return frames;
        }
    }
}

// Opens, decodes and closes; returns the first error.
static inline esp_err_t decode(const uint8_t *data, size_t len, const char *hint, size_t *frames,
                               aka_codec_info_t *info)
{
    aka_codec_t *codec = NULL;
    *frames = 0;
    esp_err_t err = aka_codec_open_src(memory(data, len, true), hint, &codec);
    if (err != ESP_OK) {
        return err;
    }
    if (info != NULL) {
        *info = *aka_codec_info(codec);
    }
    *frames = drain(codec, out, 1000, &err);
    aka_codec_close(codec);
    return err;
}

// How far the decoded channel lies below its difference from the source, in dB.
static inline double snr_db(const int32_t *stereo, int channel, size_t frames,
                            int32_t (*source)(int), size_t delay)
{
    double signal = 0;
    double noise = 1;
    for (size_t i = delay; i < frames; i++) {
        const double wanted = source((int)(i - delay));
        const double difference = stereo[2 * i + channel] - wanted;
        signal += wanted * wanted;
        noise += difference * difference;
    }
    return 10 * log10(signal / noise);
}
