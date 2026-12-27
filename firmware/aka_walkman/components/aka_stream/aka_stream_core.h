// The inside of a stream: the producer (one task) that fills the buffer, and
// what the sources read. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "aka_stream.h"
#include "aka_stream_buffer.h"
#include "aka_stream_client.h"
#include "aka_stream_filter.h"
#include "aka_stream_icy.h"

#define AKA_STREAM_TAG "radio" // the log lines the radio is checked by

#define AKA_STREAM_NET_CHUNK 4096
// A source is given once this much is there, or less after the wait below.
#define AKA_STREAM_PREBUFFER_BYTES (48 * 1024)
#define AKA_STREAM_PREBUFFER_MIN (8 * 1024)
#define AKA_STREAM_PREBUFFER_MS 1500
// A read waits this long for data before the source ends; longer for a stream
// whose decoder cannot go on where it stopped.
#define AKA_STREAM_UNDERRUN_MS 2000
#define AKA_STREAM_STARVE_MS 5000
// Nor may the reads of a source wait this long in all for these many bytes: the
// decoder asks until its window is full, and a trickle would hold the player.
// Stations from 16 kbit/s up stay within it.
#define AKA_STREAM_BLOCK_MS 6500
#define AKA_STREAM_BLOCK_BYTES (12 * 1024)
#define AKA_STREAM_STALL_MS 8000   // silent for this long, the connection is gone
#define AKA_STREAM_BACKOFF_MAX_MS 8000

struct aka_stream {
    void *mutex;

    // ---- behind the mutex ----
    aka_buffer_t buffer;
    char url[AKA_STREAM_URL_MAX];
    aka_stream_error_t error;
    int http_status;
    unsigned reconnects;
    char name[AKA_STREAM_NAME_MAX];
    char hint[8];
    uint16_t bitrate_kbps;
    uint32_t filling_since; // when the buffer last stopped being empty
    bool finished;          // no more bytes will come
    bool failed;
    bool closing;     // aka_stream_close() has been called
    bool start_over;  // the decoder cannot resume: drop and connect anew
    bool source_open; // a source holds this stream
    int refs;         // the opener, the task and an open source
    bool live;        // no end: a reconnect starts anywhere
    bool resumable;   // a new decoder can start in the middle

    // ---- the producer's own ----
    bool connected;
    bool started; // data has come at least once
    int64_t length; // of a reply with an end, else -1
    uint64_t received; // bytes of the body, as sent
    uint32_t retry_at;
    uint32_t heard_at; // when bytes last came
    aka_client_t client;
    aka_icy_t icy;
    aka_chunked_t chunked;
    aka_filter_t filter;
    uint8_t chunk[AKA_STREAM_NET_CHUNK];
};

// One piece of the producer's work. false: there is nothing more to do, and the
// task calls aka_stream_core_task_done() and ends.
bool aka_stream_core_step(aka_stream_t *stream);
void aka_stream_core_task_done(aka_stream_t *stream);

// Gives up one of the holds on the stream; the last one frees it.
void aka_stream_core_unref(aka_stream_t *stream);
// Whether a source would have enough to start. The mutex is held.
bool aka_stream_core_ready(const aka_stream_t *stream);
