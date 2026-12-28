// The built-in alarm tone, for when no source can be played: a WAV that is made
// as it is read. Three beeps of 1 kHz every 2 s at -12 dBFS, a minute of it.
// Plain C, tested on the host.
#include <math.h>
#include <string.h>

#include "aka_clock_tone.h"

#define RATE 48000u
#define FRAME_BYTES 4u // two 16-bit channels
#define PERIOD 48u     // of 1 kHz, in frames
#define AMPLITUDE 8192 // of 32767
#define SECONDS 60u
#define DATA_BYTES (RATE * FRAME_BYTES * SECONDS)
#define TOTAL_BYTES (AKA_CLOCK_TONE_HEADER_BYTES + DATA_BYTES)
#define CYCLE (RATE * 2u)       // frames from one group of beeps to the next
#define BEEP (RATE / 5u)        // 0.2 s
#define SPACE (RATE * 3u / 10u) // from one beep to the next
#define BEEPS 3u
#define RAMP 240u // 5 ms, so that a beep does not click

static void put_le(uint8_t *out, uint32_t value, int bytes)
{
    for (int i = 0; i < bytes; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
}

static void make_header(uint8_t *header)
{
    memcpy(header, "RIFF", 4);
    put_le(header + 4, TOTAL_BYTES - 8, 4);
    memcpy(header + 8, "WAVEfmt ", 8);
    put_le(header + 16, 16, 4);
    put_le(header + 20, 1, 2); // PCM
    put_le(header + 22, 2, 2);
    put_le(header + 24, RATE, 4);
    put_le(header + 28, RATE * FRAME_BYTES, 4);
    put_le(header + 32, FRAME_BYTES, 2);
    put_le(header + 34, 16, 2);
    memcpy(header + 36, "data", 4);
    put_le(header + 40, DATA_BYTES, 4);
}

static int16_t sample_at(const aka_clock_tone_t *tone, uint32_t frame)
{
    const uint32_t in_cycle = frame % CYCLE;
    if (in_cycle / SPACE >= BEEPS) {
        return 0;
    }
    const uint32_t in_beep = in_cycle % SPACE;
    if (in_beep >= BEEP) {
        return 0;
    }
    const uint32_t left = BEEP - in_beep;
    uint32_t edge = in_beep < left ? in_beep : left;
    edge = edge < RAMP ? edge : RAMP;
    return (int16_t)((int32_t)tone->wave[frame % PERIOD] * (int32_t)edge / (int32_t)RAMP);
}

static int tone_read(aka_src_t *src, void *buffer, size_t len)
{
    aka_clock_tone_t *tone = (aka_clock_tone_t *)src;
    uint8_t *out = buffer;
    size_t done = 0;
    while (done < len && tone->at < TOTAL_BYTES) {
        if (tone->at < AKA_CLOCK_TONE_HEADER_BYTES) {
            out[done] = tone->header[tone->at];
        } else {
            const uint32_t data = tone->at - AKA_CLOCK_TONE_HEADER_BYTES;
            const uint16_t sample = (uint16_t)sample_at(tone, data / FRAME_BYTES);
            out[done] = (uint8_t)((data & 1u) != 0 ? sample >> 8 : sample);
        }
        done++;
        tone->at++;
    }
    return (int)done;
}

static esp_err_t tone_seek(aka_src_t *src, uint64_t offset)
{
    if (offset > TOTAL_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    ((aka_clock_tone_t *)src)->at = (uint32_t)offset;
    return ESP_OK;
}

static uint64_t tone_tell(aka_src_t *src)
{
    return ((aka_clock_tone_t *)src)->at;
}

static int64_t tone_size(aka_src_t *src)
{
    (void)src;
    return TOTAL_BYTES;
}

aka_src_t *aka_clock_tone_init(aka_clock_tone_t *tone, void (*close)(aka_src_t *src))
{
    *tone = (aka_clock_tone_t){
        .src = {.read = tone_read,
                .seek = tone_seek,
                .tell = tone_tell,
                .size = tone_size,
                .close = close,
                .seekable = true},
    };
    make_header(tone->header);
    for (uint32_t i = 0; i < PERIOD; i++) {
        tone->wave[i] =
            (int16_t)lroundf((float)AMPLITUDE * sinf(6.2831853f * (float)i / (float)PERIOD));
    }
    return &tone->src;
}
