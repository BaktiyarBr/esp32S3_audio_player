// The producer: connects, reads, filters and fills the buffer, and reconnects
// after a drop. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_stream_core.h"
#include "esp_log.h"

#define TAG AKA_STREAM_TAG
#define IDLE_MS 20
#define BACKOFF_SLICE_MS 100
#define BACKOFF_FIRST_MS 1000
#define READ_SLICE_MS 100
// Room for the most one read can turn into.
#define ROOM_WANTED (AKA_FILTER_HELD_MAX + AKA_FRAMES_HELD_MAX + AKA_STREAM_NET_CHUNK)

static void lock(aka_stream_t *stream)
{
    aka_stream_port_lock(stream->mutex);
}

static void unlock(aka_stream_t *stream)
{
    aka_stream_port_unlock(stream->mutex);
}

static bool closing(void *ctx)
{
    aka_stream_t *stream = ctx;
    lock(stream);
    const bool asked = stream->closing;
    unlock(stream);
    return asked;
}

// ---------------- what comes out of the pipeline ----------------

static void on_data(void *ctx, const uint8_t *data, size_t len)
{
    aka_stream_t *stream = ctx;
    lock(stream);
    if (stream->closing) { // the buffer is gone
        unlock(stream);
        return;
    }
    if (aka_buffer_used(&stream->buffer) == 0) {
        stream->filling_since = aka_stream_port_now_ms();
    }
    aka_buffer_write(&stream->buffer, data, len); // room is seen to first
    unlock(stream);
}

static void on_boundary(void *ctx)
{
    aka_stream_t *stream = ctx;
    lock(stream);
    aka_buffer_bound(&stream->buffer);
    unlock(stream);
}

static aka_stream_sink_t sink_of(aka_stream_t *stream)
{
    return (aka_stream_sink_t){.data = on_data, .boundary = on_boundary, .ctx = stream};
}

static void on_audio(void *ctx, const uint8_t *data, size_t len)
{
    aka_stream_t *stream = ctx;
    const aka_stream_sink_t sink = sink_of(stream);
    aka_filter_feed(&stream->filter, data, len, &sink);
}

static void on_title(void *ctx, const char *title)
{
    aka_stream_t *stream = ctx;
    lock(stream);
    aka_buffer_title(&stream->buffer, title);
    unlock(stream);
}

// ---------------- the connection ----------------

static void disconnect(aka_stream_t *stream)
{
    aka_stream_net_close(stream->client.net);
    stream->client.net = NULL;
    stream->connected = false;
}

static void fail(aka_stream_t *stream, aka_stream_error_t error, int status)
{
    disconnect(stream);
    lock(stream);
    stream->failed = true;
    stream->error = error;
    stream->http_status = status;
    unlock(stream);
}

// No more bytes will come.
static void finish(aka_stream_t *stream)
{
    disconnect(stream);
    if (!stream->started) {
        fail(stream, AKA_STREAM_ERR_UNSUPPORTED, 0);
        return;
    }
    lock(stream);
    stream->finished = true;
    unlock(stream);
}

static void schedule_retry(aka_stream_t *stream)
{
    lock(stream);
    const unsigned attempt = ++stream->reconnects;
    unlock(stream);
    uint32_t delay = BACKOFF_FIRST_MS;
    for (unsigned i = 1; i < attempt && delay < AKA_STREAM_BACKOFF_MAX_MS; i++) {
        delay *= 2;
    }
    stream->retry_at = aka_stream_port_now_ms() + delay;
    ESP_LOGI(TAG, "reconnect n=%u", attempt);
}

// The connection broke off.
static void drop(aka_stream_t *stream)
{
    disconnect(stream);
    if (stream->started) {
        schedule_retry(stream);
    } else {
        fail(stream, AKA_STREAM_ERR_CONNECT, 0); // it never gave any audio
    }
}

// Passes on body bytes as they came off the connection.
static void feed(aka_stream_t *stream, uint8_t *data, size_t len)
{
    const aka_http_head_t *head = &stream->client.head;
    if (len == 0) {
        return;
    }
    stream->received += len;
    if (head->chunked) {
        len = aka_chunked_decode(&stream->chunked, data, len);
    }
    const aka_icy_sink_t sink = {.audio = on_audio, .title = on_title, .ctx = stream};
    aka_icy_feed(&stream->icy, data, len, &sink);
    stream->started = stream->started || stream->filter.given;
    lock(stream);
    snprintf(stream->hint, sizeof(stream->hint), "%s", aka_filter_hint(&stream->filter));
    stream->resumable = aka_filter_resumable(&stream->filter);
    if (len > 0 && stream->started) {
        stream->reconnects = 0;
    }
    unlock(stream);
    if (stream->filter.failed) {
        fail(stream, AKA_STREAM_ERR_UNSUPPORTED, 0);
    } else if ((stream->length >= 0 && stream->received >= (uint64_t)stream->length)
               || (stream->chunked.done && !head->icy)) {
        finish(stream);
    } else if (stream->chunked.failed || stream->chunked.done) {
        drop(stream);
    }
}

// A reply that starts the stream, from its beginning or from anywhere.
static bool begin(aka_stream_t *stream)
{
    const aka_http_head_t *head = &stream->client.head;
    if (!stream->started) {
        if (!aka_filter_start(&stream->filter, head->content_type)) {
            fail(stream, AKA_STREAM_ERR_UNSUPPORTED, 0);
            return false;
        }
    } else {
        const aka_stream_sink_t sink = sink_of(stream);
        aka_filter_restart(&stream->filter, &sink);
    }
    stream->received = 0;
    stream->length = head->chunked || head->icy ? -1 : head->content_length;
    lock(stream);
    stream->live = stream->length < 0;
    stream->bitrate_kbps = head->bitrate_kbps;
    snprintf(stream->name, sizeof(stream->name), "%s", head->name);
    unlock(stream);
    return true;
}

// The open connection's reply: from byte `from` on, or the whole if that is 0.
static void accept(aka_stream_t *stream, uint64_t from)
{
    const aka_http_head_t *head = &stream->client.head;
    if (from > 0 && (head->status != 206 || head->range_start != (int64_t)from)) {
        finish(stream); // a file that cannot be resumed ends where it broke
        return;
    }
    if (from == 0 && !begin(stream)) {
        return;
    }
    aka_icy_reset(&stream->icy, head->metaint);
    aka_chunked_reset(&stream->chunked);
    stream->connected = true;
    stream->heard_at = aka_stream_port_now_ms();
    feed(stream, stream->client.work, stream->client.body_len);
}

static void connect_step(aka_stream_t *stream)
{
    const int32_t wait = (int32_t)(stream->retry_at - aka_stream_port_now_ms());
    if (stream->started && wait > 0) {
        aka_stream_port_sleep(wait < BACKOFF_SLICE_MS ? (uint32_t)wait : BACKOFF_SLICE_MS);
        return;
    }
    // A reply with a length goes on where it was.
    const uint64_t from = stream->started && stream->length >= 0 ? stream->received : 0;
    char url[AKA_STREAM_URL_MAX];
    snprintf(url, sizeof(url), "%s", stream->url);
    int status = 0;
    const aka_stream_error_t error = aka_client_open(&stream->client, url, from, closing, stream,
                                                     &status);
    if (closing(stream)) {
        return;
    }
    if (error == AKA_STREAM_NO_ERROR) {
        accept(stream, from);
    } else if (stream->started) {
        schedule_retry(stream);
    } else {
        fail(stream, error, status);
    }
}

static void read_step(aka_stream_t *stream)
{
    lock(stream);
    const size_t room = aka_buffer_free(&stream->buffer);
    unlock(stream);
    const uint32_t now = aka_stream_port_now_ms();
    if (room < ROOM_WANTED) {
        stream->heard_at = now; // the silence is our own
        aka_stream_port_sleep(IDLE_MS);
        return;
    }
    const int got = aka_stream_net_read(stream->client.net, stream->chunk, sizeof(stream->chunk),
                                        READ_SLICE_MS);
    if (got > 0) {
        stream->heard_at = aka_stream_port_now_ms();
        feed(stream, stream->chunk, (size_t)got);
    } else if (got != AKA_NET_WAIT
               || aka_stream_port_now_ms() - stream->heard_at >= AKA_STREAM_STALL_MS) {
        drop(stream);
    }
}

bool aka_stream_core_step(aka_stream_t *stream)
{
    lock(stream);
    const bool anew = stream->start_over;
    stream->start_over = false;
    // A finished file that can only be decoded from its start may be wanted
    // again, until the stream is closed.
    const bool stop = stream->closing || stream->failed || (stream->finished && stream->resumable);
    const bool resting = stream->finished && !anew;
    if (anew) {
        aka_buffer_clear(&stream->buffer);
        stream->finished = false;
    }
    unlock(stream);
    if (stop) {
        disconnect(stream);
        return false;
    }
    if (anew) {
        disconnect(stream);
        stream->received = 0; // from the top
        stream->retry_at = aka_stream_port_now_ms();
    } else if (resting) {
        aka_stream_port_sleep(IDLE_MS);
    } else if (stream->connected) {
        read_step(stream);
    } else {
        connect_step(stream);
    }
    return true;
}

// ---------------- the object ----------------

static void destroy(aka_stream_t *stream)
{
    aka_stream_net_close(stream->client.net);
    if (stream->mutex != NULL) {
        aka_stream_port_mutex_delete(stream->mutex);
    }
    aka_stream_port_free(stream->buffer.data);
    aka_stream_port_free(stream);
}

void aka_stream_core_unref(aka_stream_t *stream)
{
    lock(stream);
    const bool last = --stream->refs == 0;
    unlock(stream);
    if (last) {
        destroy(stream);
    }
}

void aka_stream_core_task_done(aka_stream_t *stream)
{
    disconnect(stream);
    aka_stream_core_unref(stream);
}

esp_err_t aka_stream_open(const char *url, aka_stream_t **out)
{
    aka_url_t parsed;
    if (out == NULL || !aka_url_parse(url, &parsed)) {
        return ESP_ERR_INVALID_ARG;
    }
    *out = NULL;
    aka_stream_t *stream = aka_stream_port_alloc(sizeof(*stream));
    if (stream == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(stream, 0, sizeof(*stream));
    stream->length = -1;
    stream->refs = 2; // the opener's and the task's
    snprintf(stream->url, sizeof(stream->url), "%s", url);
    uint8_t *memory = aka_stream_port_alloc(AKA_STREAM_BUFFER_BYTES);
    stream->mutex = aka_stream_port_mutex_new();
    aka_buffer_init(&stream->buffer, memory, AKA_STREAM_BUFFER_BYTES);
    if (memory == NULL || stream->mutex == NULL || !aka_stream_port_start(stream)) {
        destroy(stream);
        return ESP_ERR_NO_MEM;
    }
    *out = stream;
    return ESP_OK;
}

void aka_stream_close(aka_stream_t *stream)
{
    if (stream == NULL) {
        return;
    }
    lock(stream);
    stream->closing = true;
    // The big part goes now; a connect that is still under way keeps the rest
    // for a few seconds. Nothing reads or writes the buffer once closing is set.
    aka_stream_port_free(stream->buffer.data);
    stream->buffer.data = NULL;
    unlock(stream);
    aka_stream_core_unref(stream);
}
