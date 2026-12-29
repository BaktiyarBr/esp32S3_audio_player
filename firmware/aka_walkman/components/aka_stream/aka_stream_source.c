// What the rest of the player sees of a stream: its state, and byte sources
// over its buffer. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_stream_core.h"

#define WAIT_SLICE_MS 20
#define POLL_MS 50

typedef struct {
    aka_src_t base;
    aka_stream_t *stream;
    aka_stream_closed_fn closed;
    void *ctx;
    uint64_t offset;
    bool ran_out; // ended by itself
    bool by_end;  // at a boundary or the end, not for want of data
    bool owns;    // closing it closes the stream
    uint32_t waited_ms; // for the bytes counted in `given`
    size_t given;
} view_t;

static void lock(aka_stream_t *stream)
{
    aka_stream_port_lock(stream->mutex);
}

static void unlock(aka_stream_t *stream)
{
    aka_stream_port_unlock(stream->mutex);
}

bool aka_stream_core_ready(const aka_stream_t *stream)
{
    const size_t used = aka_buffer_used(&stream->buffer);
    if (used == 0 || stream->start_over) {
        return false; // what is there is about to be dropped
    }
    const aka_buffer_t *buffer = &stream->buffer;
    const bool whole_link = buffer->bound_count > 0 && buffer->bounds[0] > buffer->tail;
    const bool waited = aka_stream_port_now_ms() - stream->filling_since >= AKA_STREAM_PREBUFFER_MS;
    return stream->finished || whole_link || used >= AKA_STREAM_PREBUFFER_BYTES
           || (used >= AKA_STREAM_PREBUFFER_MIN && waited);
}

void aka_stream_info(aka_stream_t *stream, aka_stream_info_t *out)
{
    lock(stream);
    const size_t used = aka_buffer_used(&stream->buffer);
    *out = (aka_stream_info_t){
        .state = stream->failed                  ? AKA_STREAM_FAILED
                 : aka_stream_core_ready(stream) ? AKA_STREAM_READY
                 : stream->finished && used == 0 ? AKA_STREAM_FINISHED
                                                 : AKA_STREAM_WAITING,
        .error = stream->error,
        .http_status = stream->http_status,
        .reconnects = stream->reconnects,
        .buffered = used,
        .bitrate_kbps = stream->bitrate_kbps,
    };
    // The hint points into the stream, which outlives the information's use.
    out->hint = stream->hint;
    snprintf(out->name, sizeof(out->name), "%s", stream->name);
    snprintf(out->title, sizeof(out->title), "%s", aka_buffer_current_title(&stream->buffer));
    unlock(stream);
}

static esp_err_t why(aka_stream_error_t error)
{
    switch (error) {
    case AKA_STREAM_ERR_UNSUPPORTED: return ESP_ERR_NOT_SUPPORTED;
    case AKA_STREAM_ERR_NO_MEMORY: return ESP_ERR_NO_MEM;
    default: return ESP_FAIL;
    }
}

esp_err_t aka_stream_wait(aka_stream_t *stream, uint32_t timeout_ms)
{
    const uint32_t since = aka_stream_port_now_ms();
    for (;;) {
        aka_stream_info_t info;
        aka_stream_info(stream, &info);
        if (info.state == AKA_STREAM_READY) {
            return ESP_OK;
        }
        if (info.state == AKA_STREAM_FAILED || info.state == AKA_STREAM_FINISHED) {
            return why(info.error);
        }
        if (aka_stream_port_now_ms() - since >= timeout_ms) {
            return ESP_ERR_TIMEOUT;
        }
        aka_stream_port_sleep(POLL_MS);
    }
}

// Counts what was waited for and what came of it.
static void count(view_t *view, uint32_t waited, size_t got)
{
    view->waited_ms += waited;
    view->given += got;
    if (view->given >= AKA_STREAM_BLOCK_BYTES) {
        view->waited_ms = 0;
        view->given = 0;
    }
}

// Waits for data; then this source has ended.
static int view_read(aka_src_t *src, void *buffer, size_t len)
{
    view_t *view = (view_t *)src;
    aka_stream_t *stream = view->stream;
    const uint32_t since = aka_stream_port_now_ms();
    while (!view->ran_out && len > 0) {
        const uint32_t waited = aka_stream_port_now_ms() - since;
        lock(stream);
        if (stream->closing) {
            unlock(stream);
            return 0;
        }
        const bool slow = view->waited_ms + waited >= AKA_STREAM_BLOCK_MS;
        const size_t got = aka_buffer_read(&stream->buffer, buffer, len);
        const bool over = aka_buffer_at_bound(&stream->buffer) || stream->finished
                          || stream->failed;
        const uint32_t patience = stream->resumable ? AKA_STREAM_UNDERRUN_MS : AKA_STREAM_STARVE_MS;
        unlock(stream);
        if (got > 0) {
            view->offset += got;
            count(view, waited, got);
            return (int)got;
        }
        if (over || slow || waited >= patience) {
            view->ran_out = true;
            view->by_end = over;
            break;
        }
        aka_stream_port_sleep(WAIT_SLICE_MS);
    }
    return 0;
}

static esp_err_t view_seek(aka_src_t *src, uint64_t offset)
{
    (void)src;
    (void)offset;
    return ESP_ERR_NOT_SUPPORTED;
}

static uint64_t view_tell(aka_src_t *src)
{
    return ((view_t *)src)->offset;
}

static int64_t view_size(aka_src_t *src)
{
    (void)src;
    return AKA_SRC_SIZE_UNKNOWN;
}

static void view_close(aka_src_t *src)
{
    view_t *view = (view_t *)src;
    aka_stream_t *stream = view->stream;
    lock(stream);
    stream->source_open = false;
    // Without its header this stream cannot go on: only a new connection gives
    // it again, a file from its top.
    if (view->ran_out && !view->by_end && !stream->resumable) {
        stream->start_over = true;
        stream->finished = false;
        aka_buffer_clear(&stream->buffer);
    }
    if (view->owns) {
        stream->closing = true; // the task ends by itself; this may not wait
    }
    unlock(stream);
    if (view->closed != NULL) {
        view->closed(view->ctx, view->ran_out);
    }
    if (view->owns) {
        aka_stream_core_unref(stream); // the opener's hold
    }
    aka_stream_core_unref(stream);
    aka_stream_port_free(view);
}

static esp_err_t make_view(aka_stream_t *stream, aka_stream_closed_fn closed, void *ctx,
                           view_t **out)
{
    view_t *view = aka_stream_port_alloc(sizeof(*view));
    if (view == NULL) {
        return ESP_ERR_NO_MEM;
    }
    *view = (view_t){
        .base = {.read = view_read,
                 .seek = view_seek,
                 .tell = view_tell,
                 .size = view_size,
                 .close = view_close,
                 .seekable = false},
        .stream = stream,
        .closed = closed,
        .ctx = ctx,
    };
    lock(stream);
    const bool taken = stream->source_open;
    if (!taken) {
        stream->source_open = true;
        stream->refs++;
        aka_buffer_pass_bound(&stream->buffer);
    }
    unlock(stream);
    if (taken) {
        aka_stream_port_free(view);
        return ESP_ERR_INVALID_STATE;
    }
    *out = view;
    return ESP_OK;
}

esp_err_t aka_stream_source(aka_stream_t *stream, aka_stream_closed_fn closed, void *ctx,
                            aka_src_t **out)
{
    if (stream == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    view_t *view = NULL;
    const esp_err_t err = make_view(stream, closed, ctx, &view);
    if (err == ESP_OK) {
        *out = &view->base;
    }
    return err;
}

#define OPEN_TIMEOUT_MS 10000

esp_err_t aka_src_http_open(const char *url, aka_src_t **out, const char **hint)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_stream_t *stream = NULL;
    esp_err_t err = aka_stream_open(url, &stream);
    if (err != ESP_OK) {
        return err;
    }
    err = aka_stream_wait(stream, OPEN_TIMEOUT_MS);
    view_t *view = NULL;
    if (err == ESP_OK) {
        err = make_view(stream, NULL, NULL, &view);
    }
    if (err != ESP_OK) {
        aka_stream_close(stream);
        return err;
    }
    view->owns = true;
    if (hint != NULL) {
        *hint = stream->hint; // lives as long as the source
    }
    *out = &view->base;
    return ESP_OK;
}

const char *aka_stream_error_text(aka_stream_error_t error)
{
    switch (error) {
    case AKA_STREAM_NO_ERROR: return "ok";
    case AKA_STREAM_ERR_CONNECT: return "connect failed";
    case AKA_STREAM_ERR_TLS: return "tls error";
    case AKA_STREAM_ERR_HTTP: return "server error";
    case AKA_STREAM_ERR_UNSUPPORTED: return "unsupported";
    case AKA_STREAM_ERR_NO_MEMORY: return "no memory";
    }
    return "error";
}
