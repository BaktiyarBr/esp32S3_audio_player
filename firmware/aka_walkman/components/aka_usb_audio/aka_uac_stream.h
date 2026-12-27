// The received sound on its way into the audio engine: when the engine is
// opened and closed, how much is kept buffered, and the counters. One task
// calls it; the engine is reached through a port, so the host tests fake it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_uac_flow.h"
#include "esp_err.h"

// Latency: what the engine holds, plus the output's own buffer, plus one frame.
// It starts at TARGET and may drift up to MAX before sound is dropped. A stream
// starts with TARGET of silence: opening the output takes a while, and what
// arrives meanwhile is dropped, so that it does not add to the latency.
#define AKA_UAC_TARGET_MS 28
#define AKA_UAC_MAX_MS 40
#define AKA_UAC_DMA_MS 16 // the output's buffer (aka_uac_sink.c), rounded up
#define AKA_UAC_USB_MS 1  // a packet waits one USB frame
#define AKA_UAC_IDLE_MS 100 // no data for so long ends the stream
#define AKA_UAC_FADE_MS 10  // the sound comes in from silence

#define AKA_UAC_CHUNK_FRAMES 196 // one packet at 192 kHz, and a few

// What the host sends now.
typedef struct {
    bool on; // a stream is selected, at a rate its format allows
    uint32_t rate;
    uint8_t bits;
    uint8_t subslot;
    uint32_t generation; // changes whenever the stream is another one
} aka_uac_format_t;

typedef struct {
    esp_err_t (*open)(void *ctx, uint32_t rate, uint8_t bits);
    esp_err_t (*pause)(void *ctx, bool pause);
    esp_err_t (*write)(void *ctx, const int32_t *frames, size_t n);
    void (*close)(void *ctx); // plays out what is buffered, then silence
    // Frames given to the output and underruns, both counted since boot.
    void (*played)(void *ctx, uint64_t *frames, uint32_t *underruns);
    void *ctx;
} aka_uac_port_t;

typedef enum {
    AKA_UAC_IDLE,
    AKA_UAC_PLAYING,
} aka_uac_phase_t;

typedef struct {
    uint32_t underruns;
    uint32_t overflows;
    uint32_t buffered_ms;
    uint32_t latency_ms;
} aka_uac_stats_t;

typedef struct {
    const aka_uac_port_t *port;
    aka_uac_ring_t *ring;
    aka_uac_phase_t phase;
    aka_uac_format_t format; // of the open stream
    uint64_t written;        // frames given to the engine since open
    uint64_t played_base;
    uint32_t underruns_seen;
    uint32_t faded; // frames of the fade-in that have passed
    uint32_t level; // frames in the engine, smoothed
    uint32_t data_ms;
    bool just_opened; // the time without data counts from the next step
    uint32_t underruns; // since init
    uint32_t overflows;
    uint8_t raw[AKA_UAC_CHUNK_FRAMES * 6];
    int32_t samples[AKA_UAC_CHUNK_FRAMES * 2];
} aka_uac_stream_t;

void aka_uac_stream_init(aka_uac_stream_t *stream, const aka_uac_port_t *port,
                         aka_uac_ring_t *ring);
// Moves what has arrived into the engine; opens and closes it as `want` says.
// Call it for every packet and every few milliseconds.
void aka_uac_stream_step(aka_uac_stream_t *stream, const aka_uac_format_t *want, uint32_t now_ms);
// Closes the engine if it is open.
void aka_uac_stream_stop(aka_uac_stream_t *stream);
// How many frames fewer than wanted are buffered; 0 while not playing.
int32_t aka_uac_stream_missing(const aka_uac_stream_t *stream);
aka_uac_stats_t aka_uac_stream_stats(const aka_uac_stream_t *stream);
