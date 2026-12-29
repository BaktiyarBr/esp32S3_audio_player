// The control connection and the stream. Nothing here logs what is sent or
// received: it holds the player's MAC address.
#include "lyrion_net.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "lyrion_query.h"
#include "lyrion_socket.h"

#define CONNECT_WAIT_MS 3000
#define SILENT_MS 35000 // the server asks for our state every few seconds
#define HEADER_BYTES 4096
#define SCRATCH_BYTES 4096
#define LENGTH_BYTES 2

struct lyrion_net {
    lyrion_server_t server;
    int control;
    bool broken; // a send to the server failed
    uint32_t heard_ms;
    uint8_t frame[LENGTH_BYTES + LYRION_FRAME_MAX];
    size_t frame_len;
    // The stream.
    int stream;
    bool open;
    bool hold; // nothing past the header until lyrion_port_stream_continue()
    bool headers;
    bool done;
    bool failed;
    uint64_t bytes;
    lyrion_icy_t icy;
    lyrion_ring_t *ring;
    char header[HEADER_BYTES + 1];
    size_t header_len; // up to the empty line
    size_t got_len;    // with what came after it
    char scratch[SCRATCH_BYTES];
};

static lyrion_net_t *instance; // what lyrion_port.h's calls act on

size_t lyrion_net_bytes(void)
{
    return sizeof(struct lyrion_net);
}

lyrion_net_t *lyrion_net_init(void *memory, lyrion_ring_t *ring)
{
    instance = memory;
    memset(instance, 0, sizeof(*instance));
    instance->control = -1;
    instance->stream = -1;
    instance->ring = ring;
    return instance;
}

// ---------------- the stream ----------------

static void close_stream_socket(void)
{
    if (instance->stream >= 0) {
        close(instance->stream);
        instance->stream = -1;
    }
}

static void end_stream(bool broken)
{
    close_stream_socket();
    instance->done = !broken;
    instance->failed = broken;
    lyrion_ring_end(instance->ring, broken);
}

void lyrion_port_stream_close(void)
{
    close_stream_socket();
    instance->open = false;
    instance->headers = false;
    instance->done = false;
    instance->failed = false;
    instance->bytes = 0;
    instance->header_len = 0;
    instance->got_len = 0;
    lyrion_ring_reset(instance->ring);
}

void lyrion_port_stream_open(uint32_t ip4, uint16_t port, const char *request, size_t len,
                             bool wait)
{
    lyrion_port_stream_close();
    instance->open = true;
    instance->hold = wait;
    instance->icy = lyrion_icy_start(0);
    instance->stream = lyrion_socket_connect(ip4 != 0 ? ip4 : instance->server.ip4, port,
                                             CONNECT_WAIT_MS);
    if (instance->stream < 0 || !lyrion_socket_send(instance->stream, request, len)) {
        end_stream(true);
    }
}

// What arrived behind the header goes into the ring, which is empty.
static void take_leftover(void)
{
    const size_t n = instance->got_len - instance->header_len;
    uint8_t *at = NULL;
    if (n == 0 || lyrion_ring_space(instance->ring, &at) < n) {
        return;
    }
    memcpy(at, instance->header + instance->header_len, n);
    const size_t kept = lyrion_icy_strip(&instance->icy, at, n);
    lyrion_ring_commit(instance->ring, kept);
    instance->bytes += kept;
    instance->got_len = instance->header_len;
}

void lyrion_port_stream_continue(uint32_t icy_interval)
{
    if (!instance->open || !instance->hold) {
        return;
    }
    instance->hold = false;
    instance->icy = lyrion_icy_start(icy_interval);
    if (instance->headers) {
        take_leftover();
    }
}

void lyrion_port_stream_status(lyrion_stream_t *out)
{
    *out = (lyrion_stream_t){.open = instance->open,
                             .headers = instance->headers,
                             .header = instance->header,
                             .header_len = instance->header_len,
                             .done = instance->done,
                             .failed = instance->failed,
                             .bytes = instance->bytes,
                             .fill = (uint32_t)lyrion_ring_fill(instance->ring),
                             .size = (uint32_t)instance->ring->size};
}

static bool status_ok(const char *header)
{
    const char *code = strchr(header, ' '); // "HTTP/1.0 200 OK" or "ICY 200 OK"
    return code != NULL && code[1] == '2';
}

static void read_header(void)
{
    const ssize_t n = recv(instance->stream, instance->header + instance->got_len,
                           HEADER_BYTES - instance->got_len, 0);
    if (n <= 0) {
        end_stream(true);
        return;
    }
    instance->got_len += (size_t)n;
    instance->header[instance->got_len] = '\0';
    const char *end = strstr(instance->header, "\r\n\r\n");
    if (end == NULL) {
        if (instance->got_len == HEADER_BYTES) {
            end_stream(true);
        }
        return;
    }
    instance->header_len = (size_t)(end - instance->header) + 4;
    if (!status_ok(instance->header)) {
        end_stream(true);
        return;
    }
    instance->headers = true;
    if (!instance->hold) {
        take_leftover();
    }
}

static void read_body(void)
{
    uint8_t *at = NULL;
    const size_t space = lyrion_ring_space(instance->ring, &at);
    if (space == 0) {
        return;
    }
    const ssize_t n = recv(instance->stream, at, space, 0);
    if (n <= 0) {
        end_stream(n < 0);
        return;
    }
    const size_t kept = lyrion_icy_strip(&instance->icy, at, (size_t)n);
    lyrion_ring_commit(instance->ring, kept);
    instance->bytes += kept;
}

static bool wants_stream(void)
{
    if (instance->stream < 0) {
        return false;
    }
    uint8_t *at = NULL;
    return !instance->headers || (!instance->hold && lyrion_ring_space(instance->ring, &at) > 0);
}

// ---------------- the server ----------------

void lyrion_port_send(const void *data, size_t len)
{
    if (instance->control >= 0 && len > 0 && !lyrion_socket_send(instance->control, data, len)) {
        instance->broken = true;
    }
}

bool lyrion_port_meta(const uint8_t mac[LYRION_MAC_BYTES], lyrion_meta_t *out)
{
    return instance->control >= 0
           && lyrion_query_meta(&instance->server, mac, out, instance->scratch, SCRATCH_BYTES);
}

bool lyrion_net_connect(lyrion_net_t *net, const lyrion_server_t *server)
{
    lyrion_net_disconnect(net);
    net->server = *server;
    net->control = lyrion_socket_connect(server->ip4, server->port, CONNECT_WAIT_MS);
    net->broken = false;
    net->frame_len = 0;
    net->heard_ms = lyrion_port_now_ms();
    return net->control >= 0;
}

void lyrion_net_disconnect(lyrion_net_t *net)
{
    if (net->control >= 0) {
        close(net->control);
        net->control = -1;
    }
}

// Reads what there is of the next frame; false: the connection is no good.
static bool read_control(lyrion_net_t *net, lyrion_core_t *core)
{
    size_t wanted = LENGTH_BYTES;
    if (net->frame_len >= LENGTH_BYTES) {
        wanted += (size_t)(net->frame[0] << 8 | net->frame[1]);
    }
    const ssize_t n = recv(net->control, net->frame + net->frame_len, wanted - net->frame_len, 0);
    if (n <= 0) {
        return false;
    }
    net->frame_len += (size_t)n;
    net->heard_ms = lyrion_port_now_ms();
    if (net->frame_len < LENGTH_BYTES) {
        return true;
    }
    const size_t len = (size_t)(net->frame[0] << 8 | net->frame[1]);
    if (len > LYRION_FRAME_MAX) {
        return false;
    }
    if (net->frame_len == LENGTH_BYTES + len) {
        net->frame_len = 0;
        lyrion_core_message(core, net->frame + LENGTH_BYTES, len);
    }
    return true;
}

bool lyrion_net_poll(lyrion_net_t *net, lyrion_core_t *core, uint32_t wait_ms)
{
    fd_set set;
    FD_ZERO(&set);
    int top = -1;
    if (net->control >= 0) {
        FD_SET(net->control, &set);
        top = net->control;
    }
    if (wants_stream()) {
        FD_SET(net->stream, &set);
        top = net->stream > top ? net->stream : top;
    }
    struct timeval limit = {.tv_sec = wait_ms / 1000, .tv_usec = (wait_ms % 1000) * 1000};
    const int ready = select(top + 1, &set, NULL, NULL, &limit);
    if (ready < 0 && errno != EINTR) {
        return false;
    }
    if (ready > 0 && net->stream >= 0 && FD_ISSET(net->stream, &set)) {
        if (net->headers) {
            read_body();
        } else {
            read_header();
        }
    }
    if (ready > 0 && net->control >= 0 && FD_ISSET(net->control, &set)
        && !read_control(net, core)) {
        return false;
    }
    lyrion_core_tick(core);
    return net->control >= 0 && !net->broken && lyrion_port_now_ms() - net->heard_ms < SILENT_MS;
}
