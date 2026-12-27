// Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "aka_stream_client.h"
#include "aka_stream_playlist.h"

#define READ_SLICE_MS 200
#define REPLY_TIMEOUT_MS 8000
#define USER_AGENT "aka_walkman"

typedef struct {
    bool (*stop)(void *ctx);
    void *ctx;
} stopper_t;

static bool send_request(aka_client_t *client, const aka_url_t *url, uint64_t from)
{
    char *request = (char *)client->work;
    const size_t size = sizeof(client->work);
    const bool usual = url->port == (url->tls ? 443 : 80);
    char port[8] = "";
    if (!usual) {
        snprintf(port, sizeof(port), ":%u", (unsigned)url->port);
    }
    char range[40] = "";
    if (from > 0) {
        snprintf(range, sizeof(range), "Range: bytes=%" PRIu64 "-\r\n", from);
    }
    const int len = snprintf(request, size,
                             "GET %s HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: " USER_AGENT
                             "\r\nAccept: */*\r\nIcy-MetaData: 1\r\n%sConnection: close\r\n\r\n",
                             url->path, url->host, port, range);
    return len > 0 && (size_t)len < size && aka_stream_net_write(client->net, request, len);
}

// Adds to the `*len` bytes of work. false: closed, failed, too slow or stopped.
static bool read_more(aka_client_t *client, size_t *len, const stopper_t *stopper,
                      uint32_t since)
{
    while (!stopper->stop(stopper->ctx)
           && aka_stream_port_now_ms() - since < REPLY_TIMEOUT_MS) {
        const int got = aka_stream_net_read(client->net, client->work + *len,
                                            AKA_HTTP_HEAD_MAX - *len, READ_SLICE_MS);
        if (got > 0) {
            *len += (size_t)got;
            return true;
        }
        if (got != AKA_NET_WAIT) {
            return false;
        }
    }
    return false;
}

// Reads the head and leaves what came behind it at the start of work.
static aka_stream_error_t read_head(aka_client_t *client, const stopper_t *stopper)
{
    const uint32_t since = aka_stream_port_now_ms();
    size_t len = 0;
    size_t end = 0;
    while (end == 0) {
        if (len == AKA_HTTP_HEAD_MAX || !read_more(client, &len, stopper, since)) {
            return AKA_STREAM_ERR_CONNECT;
        }
        end = aka_http_head_end(client->work, len);
    }
    if (!aka_http_head_parse(client->work, end, &client->head)) {
        return AKA_STREAM_ERR_UNSUPPORTED;
    }
    client->body_len = len - end;
    memmove(client->work, client->work + end, client->body_len);
    return AKA_STREAM_NO_ERROR;
}

// The first entry of the playlist that is the body, into `url`.
static aka_stream_error_t follow_playlist(aka_client_t *client, char *url,
                                          const stopper_t *stopper)
{
    const uint32_t since = aka_stream_port_now_ms();
    size_t len = client->body_len;
    const int64_t length = client->head.content_length;
    while (len < AKA_PLAYLIST_BYTES_MAX && (length < 0 || (int64_t)len < length)
           && read_more(client, &len, stopper, since)) {
    }
    if (client->head.chunked) {
        aka_chunked_t chunked;
        aka_chunked_reset(&chunked);
        len = aka_chunked_decode(&chunked, client->work, len);
    }
    client->work[len] = '\0';
    char base[AKA_STREAM_URL_MAX];
    snprintf(base, sizeof(base), "%s", url);
    return aka_playlist_first((const char *)client->work, base, url, AKA_STREAM_URL_MAX)
               ? AKA_STREAM_NO_ERROR
               : AKA_STREAM_ERR_UNSUPPORTED;
}

static bool is_redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

// One request. *again: `url` has changed, ask there.
static aka_stream_error_t ask(aka_client_t *client, char *url, uint64_t from,
                              const stopper_t *stopper, int *status, bool *again)
{
    *again = false;
    aka_url_t parsed;
    if (!aka_url_parse(url, &parsed)) {
        return AKA_STREAM_ERR_UNSUPPORTED;
    }
    aka_stream_error_t error = aka_stream_net_open(&parsed, &client->net);
    if (error != AKA_STREAM_NO_ERROR) {
        return error;
    }
    if (!send_request(client, &parsed, from)) {
        return AKA_STREAM_ERR_CONNECT;
    }
    error = read_head(client, stopper);
    if (error != AKA_STREAM_NO_ERROR) {
        return error;
    }
    const aka_http_head_t *head = &client->head;
    if (is_redirect(head->status)) {
        char base[AKA_STREAM_URL_MAX];
        snprintf(base, sizeof(base), "%s", url);
        *again = aka_url_resolve(base, head->location, url, AKA_STREAM_URL_MAX);
        return *again ? AKA_STREAM_NO_ERROR : AKA_STREAM_ERR_UNSUPPORTED;
    }
    if (head->status != 200 && !(head->status == 206 && from > 0)) {
        *status = head->status;
        return AKA_STREAM_ERR_HTTP;
    }
    if (aka_playlist_is(head->content_type, &parsed)) {
        error = follow_playlist(client, url, stopper);
        *again = error == AKA_STREAM_NO_ERROR;
    }
    return error;
}

aka_stream_error_t aka_client_open(aka_client_t *client, char url[AKA_STREAM_URL_MAX],
                                   uint64_t from, bool (*stop)(void *ctx), void *ctx,
                                   int *status)
{
    const stopper_t stopper = {.stop = stop, .ctx = ctx};
    char at[AKA_STREAM_URL_MAX];
    snprintf(at, sizeof(at), "%s", url);
    client->net = NULL;
    *status = 0;
    aka_stream_error_t error = AKA_STREAM_ERR_UNSUPPORTED; // too many hops
    for (int hop = 0; hop <= AKA_CLIENT_HOPS_MAX; hop++) {
        bool again = false;
        error = ask(client, at, from, &stopper, status, &again);
        if (error == AKA_STREAM_NO_ERROR && !again) {
            snprintf(url, AKA_STREAM_URL_MAX, "%s", at);
            return AKA_STREAM_NO_ERROR;
        }
        aka_stream_net_close(client->net);
        client->net = NULL;
        if (!again) {
            return error;
        }
        error = AKA_STREAM_ERR_UNSUPPORTED;
    }
    return error;
}
