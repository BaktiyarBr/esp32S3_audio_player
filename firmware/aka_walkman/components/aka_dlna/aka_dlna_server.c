// See aka_dlna_server.h. Tested on the host over loopback.
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "aka_dlna_desc.h"
#include "aka_dlna_server.h"
#include "aka_dlna_ssdp.h"
#include "esp_log.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define BACKLOG 4
#define REQUEST_BYTES (AKA_DLNA_HEAD_MAX + AKA_DLNA_BODY_MAX)
#define LOCATION_MAX 64
#define MULTICAST_TTL 2
#define SECOND_NOTICE_MS 300u
#define SSDP_RETRY_MS 10000u

typedef enum {
    CLIENT_FREE,
    CLIENT_READING,
    CLIENT_WAITING, // for aka_dlna_server_reply()
    CLIENT_WRITING,
} client_state_t;

typedef struct {
    client_state_t state;
    int fd;
    unsigned char ip[4];
    char *buffer; // the request, then the reply
    size_t len;
    size_t done; // of the reply, this much is sent
    uint32_t since_ms;
    unsigned wait;
} client_t;

typedef struct {
    bool used;
    bool connected;
    bool written; // all sent: the answer is awaited
    int fd;
    char *buffer;
    size_t len;
    size_t done;
    uint32_t since_ms;
    unsigned token;
} send_t;

typedef struct {
    bool used;
    struct sockaddr_in from;
    unsigned targets;
    uint32_t due_ms;
} search_t;

struct aka_dlna_server {
    aka_dlna_server_config_t config;
    aka_dlna_handler_t handler;
    int listener;
    int ssdp; // -1 without
    uint16_t port;
    char location[LOCATION_MAX];
    client_t clients[AKA_DLNA_SERVER_CLIENTS];
    send_t sends[AKA_DLNA_SERVER_SENDS];
    search_t searches[AKA_DLNA_SEARCHES];
    uint32_t announced_ms;
    unsigned announcements;
    uint32_t ssdp_tried_ms;
};

static bool unblock(int fd)
{
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0 && fd < FD_SETSIZE;
}

static bool would_block(void)
{
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static bool near(const aka_dlna_server_t *server, uint32_t address)
{
    return (address & server->config.netmask)
           == (server->config.address & server->config.netmask);
}

// ---------------- SSDP ----------------

static void to_group(aka_dlna_server_t *server, const char *data, size_t len)
{
    struct sockaddr_in group = {.sin_family = AF_INET,
                                .sin_port = htons(AKA_DLNA_SSDP_PORT)};
    group.sin_addr.s_addr = inet_addr(AKA_DLNA_SSDP_GROUP);
    if (len > 0) {
        (void)sendto(server->ssdp, data, len, 0, (struct sockaddr *)&group, sizeof(group));
    }
}

static void announce(aka_dlna_server_t *server, bool alive)
{
    char message[AKA_DLNA_SSDP_BYTES];
    for (unsigned target = 0; server->ssdp >= 0 && target < AKA_DLNA_SSDP_TARGETS; target++) {
        to_group(server, message,
                 aka_dlna_ssdp_notify(message, sizeof(message), target, server->config.udn,
                                      server->location, alive));
    }
}

static int open_ssdp(const aka_dlna_server_config_t *config)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -1;
    }
    const int one = 1;
    const unsigned char ttl = MULTICAST_TTL;
    const struct in_addr own = {.s_addr = config->address};
    struct sockaddr_in any = {.sin_family = AF_INET, .sin_port = htons(AKA_DLNA_SSDP_PORT)};
    any.sin_addr.s_addr = htonl(INADDR_ANY);
    struct ip_mreq join = {.imr_interface = own};
    join.imr_multiaddr.s_addr = inet_addr(AKA_DLNA_SSDP_GROUP);
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(fd, (struct sockaddr *)&any, sizeof(any)) != 0
        || setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &join, sizeof(join)) != 0
        || !unblock(fd)) {
        close(fd);
        return -1;
    }
    (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &own, sizeof(own));
    (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    return fd;
}

// A datagram: a search from the own network is answered a little later.
static void hear(aka_dlna_server_t *server)
{
    char message[AKA_DLNA_SSDP_BYTES];
    struct sockaddr_in from = {0};
    socklen_t from_len = sizeof(from);
    const ssize_t got = recvfrom(server->ssdp, message, sizeof(message) - 1, 0,
                                 (struct sockaddr *)&from, &from_len);
    if (got <= 0 || from.sin_port == 0 || !near(server, from.sin_addr.s_addr)) {
        return;
    }
    message[got] = '\0';
    unsigned mx_s = 0;
    const unsigned targets =
        aka_dlna_ssdp_search(message, (size_t)got, server->config.udn, &mx_s);
    if (targets == 0) {
        return;
    }
    for (size_t i = 0; i < AKA_DLNA_SEARCHES; i++) {
        search_t *search = &server->searches[i];
        if (!search->used) {
            const uint32_t delay =
                mx_s > 0 ? server->config.random() % (mx_s * 1000u) / 2 : 0;
            *search = (search_t){.used = true, .from = from, .targets = targets,
                                 .due_ms = server->config.now_ms() + delay};
            return;
        }
    }
}

static void answer_searches(aka_dlna_server_t *server, uint32_t now)
{
    char message[AKA_DLNA_SSDP_BYTES];
    for (size_t i = 0; i < AKA_DLNA_SEARCHES; i++) {
        search_t *search = &server->searches[i];
        if (!search->used || (int32_t)(now - search->due_ms) < 0) {
            continue;
        }
        for (unsigned target = 0; target < AKA_DLNA_SSDP_TARGETS; target++) {
            const size_t len =
                (search->targets & (1u << target)) != 0
                    ? aka_dlna_ssdp_reply(message, sizeof(message), target, server->config.udn,
                                          server->location)
                    : 0;
            if (len > 0) {
                (void)sendto(server->ssdp, message, len, 0, (struct sockaddr *)&search->from,
                             sizeof(search->from));
            }
        }
        search->used = false;
    }
}

// ---------------- requests ----------------

static void drop(client_t *client)
{
    if (client->state != CLIENT_FREE) {
        close(client->fd);
        client->state = CLIENT_FREE;
    }
}

// A free place; when there is none, that of the one that has been reading or
// writing longest, so that silent connections cannot keep everyone else out.
static client_t *place(aka_dlna_server_t *server, uint32_t now)
{
    client_t *oldest = NULL;
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        client_t *client = &server->clients[i];
        if (client->state == CLIENT_FREE) {
            return client;
        }
        if (client->state != CLIENT_WAITING
            && (oldest == NULL || now - client->since_ms > now - oldest->since_ms)) {
            oldest = client;
        }
    }
    if (oldest != NULL) {
        drop(oldest);
    }
    return oldest;
}

static void greet(aka_dlna_server_t *server, uint32_t now)
{
    struct sockaddr_in from = {0};
    socklen_t len = sizeof(from);
    const int fd = accept(server->listener, (struct sockaddr *)&from, &len);
    if (fd < 0) {
        return;
    }
    client_t *client = near(server, from.sin_addr.s_addr) && unblock(fd) ? place(server, now)
                                                                         : NULL;
    if (client == NULL) {
        close(fd);
        return;
    }
    client->state = CLIENT_READING;
    client->fd = fd;
    client->len = 0;
    client->done = 0;
    client->wait = 0;
    client->since_ms = now;
    memcpy(client->ip, &from.sin_addr.s_addr, sizeof(client->ip));
}

static void start_reply(client_t *client, size_t len, uint32_t now)
{
    client->state = CLIENT_WRITING;
    client->len = len;
    client->done = 0;
    client->since_ms = now;
}

static void refuse(client_t *client, int status, uint32_t now)
{
    start_reply(client, aka_dlna_reply_head(client->buffer, AKA_DLNA_REPLY_BYTES, status,
                                            "text/plain", 0, NULL),
                now);
}

static void dispatch(aka_dlna_server_t *server, client_t *client,
                     const aka_dlna_request_t *request, uint32_t now)
{
    // The reply is built in place of the request, which the handler reads.
    char *reply = server->config.alloc(AKA_DLNA_REPLY_BYTES);
    if (reply == NULL) {
        refuse(client, 503, now);
        return;
    }
    client->buffer[request->head_len + request->body_len] = '\0';
    unsigned wait = 0;
    const size_t len = server->handler.request(server->handler.ctx, request,
                                               client->buffer + request->head_len, client->ip,
                                               reply, AKA_DLNA_REPLY_BYTES, &wait);
    if (len > 0) {
        memcpy(client->buffer, reply, len);
        start_reply(client, len, now);
    } else if (wait != 0) {
        client->state = CLIENT_WAITING;
        client->wait = wait;
        client->since_ms = now;
    } else {
        drop(client);
    }
    server->config.release(reply);
}

static void read_request(aka_dlna_server_t *server, client_t *client, uint32_t now)
{
    const ssize_t got = recv(client->fd, client->buffer + client->len,
                             REQUEST_BYTES - client->len, 0);
    if (got == 0 || (got < 0 && !would_block())) {
        drop(client);
        return;
    }
    if (got < 0) {
        return;
    }
    client->len += (size_t)got;
    aka_dlna_request_t request;
    const int status = aka_dlna_request_parse(client->buffer, client->len, &request);
    if (status == 200) {
        dispatch(server, client, &request, now);
    } else if (status != 0) {
        refuse(client, status, now);
    } else if (client->len >= REQUEST_BYTES) {
        refuse(client, 413, now);
    }
}

static void write_reply(client_t *client)
{
    const ssize_t sent = send(client->fd, client->buffer + client->done,
                              client->len - client->done, MSG_NOSIGNAL);
    if (sent < 0 && !would_block()) {
        drop(client);
        return;
    }
    client->done += sent > 0 ? (size_t)sent : 0;
    if (client->done >= client->len) {
        // What is left unread would turn the close into a reset that loses the
        // reply: it is read away first.
        char scrap[64];
        shutdown(client->fd, SHUT_WR);
        for (int i = 0; i < 8 && recv(client->fd, scrap, sizeof(scrap), 0) > 0; i++) {
        }
        drop(client);
    }
}

void aka_dlna_server_reply(aka_dlna_server_t *server, unsigned wait, const char *data,
                           size_t len)
{
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        client_t *client = &server->clients[i];
        if (client->state == CLIENT_WAITING && client->wait == wait) {
            if (len == 0 || len > AKA_DLNA_REPLY_BYTES) {
                drop(client);
                return;
            }
            memcpy(client->buffer, data, len);
            start_reply(client, len, server->config.now_ms());
        }
    }
}

// ---------------- NOTIFY ----------------

static void finish(aka_dlna_server_t *server, send_t *out, bool delivered)
{
    close(out->fd);
    out->used = false;
    server->handler.sent(server->handler.ctx, out->token, delivered);
}

bool aka_dlna_server_can_send(const aka_dlna_server_t *server)
{
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        if (!server->sends[i].used) {
            return true;
        }
    }
    return false;
}

bool aka_dlna_server_send(aka_dlna_server_t *server, const unsigned char ip[4], uint16_t port,
                          const char *data, size_t len, unsigned token)
{
    send_t *out = NULL;
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS && out == NULL; i++) {
        out = server->sends[i].used ? NULL : &server->sends[i];
    }
    if (out == NULL || len == 0 || len > AKA_DLNA_REPLY_BYTES) {
        return false;
    }
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
    memcpy(&to.sin_addr.s_addr, ip, 4);
    if (!near(server, to.sin_addr.s_addr)) {
        return false;
    }
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    if (!unblock(fd)
        || (connect(fd, (struct sockaddr *)&to, sizeof(to)) != 0 && errno != EINPROGRESS)) {
        close(fd);
        return false;
    }
    memcpy(out->buffer, data, len);
    out->used = true;
    out->connected = false;
    out->written = false;
    out->fd = fd;
    out->len = len;
    out->done = 0;
    out->since_ms = server->config.now_ms();
    out->token = token;
    return true;
}

static void push(aka_dlna_server_t *server, send_t *out)
{
    if (!out->connected) {
        int error = 0;
        socklen_t len = sizeof(error);
        if (getsockopt(out->fd, SOL_SOCKET, SO_ERROR, &error, &len) != 0 || error != 0) {
            finish(server, out, false);
            return;
        }
        out->connected = true;
    }
    const ssize_t sent = send(out->fd, out->buffer + out->done, out->len - out->done,
                              MSG_NOSIGNAL);
    if (sent < 0 && !would_block()) {
        finish(server, out, false);
        return;
    }
    out->done += sent > 0 ? (size_t)sent : 0;
    out->written = out->done >= out->len;
}

// Only the status of the answer matters.
static void hear_answer(aka_dlna_server_t *server, send_t *out)
{
    char answer[32] = "";
    const ssize_t got = recv(out->fd, answer, sizeof(answer) - 1, 0);
    if (got < 0 && would_block()) {
        return;
    }
    finish(server, out, got >= 12 && memcmp(answer, "HTTP/1.", 7) == 0 && answer[9] == '2');
}

// ---------------- the loop ----------------

static void watch(int fd, fd_set *set, int *highest)
{
    FD_SET(fd, set);
    *highest = fd > *highest ? fd : *highest;
}

static void expire(aka_dlna_server_t *server, uint32_t now)
{
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        client_t *client = &server->clients[i];
        const uint32_t patience = client->state == CLIENT_WAITING   ? AKA_DLNA_WAIT_MS
                                  : client->state == CLIENT_WRITING ? AKA_DLNA_SEND_MS
                                                                    : AKA_DLNA_REQUEST_MS;
        if (client->state != CLIENT_FREE && now - client->since_ms >= patience) {
            drop(client);
        }
    }
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        if (server->sends[i].used && now - server->sends[i].since_ms >= AKA_DLNA_SEND_MS) {
            finish(server, &server->sends[i], false);
        }
    }
}

// Once at the start, again shortly after, since a datagram may be lost, then
// now and then.
static void keep_known(aka_dlna_server_t *server, uint32_t now)
{
    if (server->ssdp < 0 && now - server->ssdp_tried_ms >= SSDP_RETRY_MS) {
        server->ssdp_tried_ms = now;
        server->ssdp = open_ssdp(&server->config);
        server->announcements = 0;
    }
    const uint32_t every = server->announcements < 2 ? SECOND_NOTICE_MS : AKA_DLNA_ANNOUNCE_MS;
    if (server->announcements == 0 || now - server->announced_ms >= every) {
        announce(server, true);
        server->announced_ms = now;
        server->announcements++;
    }
}

void aka_dlna_server_step(aka_dlna_server_t *server, uint32_t wait_ms)
{
    fd_set reads;
    fd_set writes;
    FD_ZERO(&reads);
    FD_ZERO(&writes);
    int highest = -1;
    watch(server->listener, &reads, &highest);
    if (server->ssdp >= 0) {
        watch(server->ssdp, &reads, &highest);
    }
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        const client_t *client = &server->clients[i];
        if (client->state == CLIENT_READING) {
            watch(client->fd, &reads, &highest);
        } else if (client->state == CLIENT_WRITING) {
            watch(client->fd, &writes, &highest);
        }
    }
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        const send_t *out = &server->sends[i];
        if (out->used) {
            watch(out->fd, out->written ? &reads : &writes, &highest);
        }
    }
    struct timeval timeout = {.tv_sec = wait_ms / 1000, .tv_usec = (wait_ms % 1000) * 1000};
    const int ready = select(highest + 1, &reads, &writes, NULL, &timeout);
    const uint32_t now = server->config.now_ms();
    if (ready > 0) {
        // Those there are first: a new one may take a place and its number.
        for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
            client_t *client = &server->clients[i];
            if (client->state == CLIENT_READING && FD_ISSET(client->fd, &reads)) {
                read_request(server, client, now);
            } else if (client->state == CLIENT_WRITING && FD_ISSET(client->fd, &writes)) {
                write_reply(client);
            }
        }
        for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
            send_t *out = &server->sends[i];
            if (out->used && !out->written && FD_ISSET(out->fd, &writes)) {
                push(server, out);
            } else if (out->used && out->written && FD_ISSET(out->fd, &reads)) {
                hear_answer(server, out);
            }
        }
        if (FD_ISSET(server->listener, &reads)) {
            greet(server, now);
        }
        if (server->ssdp >= 0 && FD_ISSET(server->ssdp, &reads)) {
            hear(server);
        }
    }
    expire(server, now);
    keep_known(server, now);
    if (server->ssdp >= 0) {
        answer_searches(server, now);
    }
}

// ---------------- open and close ----------------

static bool listen_on(aka_dlna_server_t *server)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    const int one = 1;
    struct sockaddr_in any = {.sin_family = AF_INET, .sin_port = htons(server->config.port)};
    any.sin_addr.s_addr = htonl(INADDR_ANY);
    socklen_t len = sizeof(any);
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(fd, (struct sockaddr *)&any, sizeof(any)) != 0 || listen(fd, BACKLOG) != 0
        || getsockname(fd, (struct sockaddr *)&any, &len) != 0 || !unblock(fd)) {
        close(fd);
        return false;
    }
    server->listener = fd;
    server->port = ntohs(any.sin_port);
    return true;
}

static void release_buffers(aka_dlna_server_t *server)
{
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        server->config.release(server->clients[i].buffer);
    }
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        server->config.release(server->sends[i].buffer);
    }
    server->config.release(server);
}

static bool take_buffers(aka_dlna_server_t *server)
{
    bool all = true;
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        // One more than a request may be, for the terminator.
        server->clients[i].buffer = server->config.alloc(REQUEST_BYTES + 1);
        all = all && server->clients[i].buffer != NULL;
    }
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        server->sends[i].buffer = server->config.alloc(AKA_DLNA_REPLY_BYTES);
        all = all && server->sends[i].buffer != NULL;
    }
    return all;
}

_Static_assert(REQUEST_BYTES >= AKA_DLNA_REPLY_BYTES, "a reply uses the request's buffer");

aka_dlna_server_t *aka_dlna_server_open(const aka_dlna_server_config_t *config,
                                        const aka_dlna_handler_t *handler)
{
    aka_dlna_server_t *server = config->alloc(sizeof(*server));
    if (server == NULL) {
        return NULL;
    }
    memset(server, 0, sizeof(*server));
    server->config = *config;
    server->handler = *handler;
    if (!take_buffers(server) || !listen_on(server)) {
        release_buffers(server);
        return NULL;
    }
    unsigned char ip[4];
    memcpy(ip, &config->address, sizeof(ip));
    snprintf(server->location, sizeof(server->location), "http://%u.%u.%u.%u:%u%s", ip[0], ip[1],
             ip[2], ip[3], (unsigned)server->port, AKA_DLNA_DESC_PATH);
    server->ssdp = open_ssdp(config);
    server->ssdp_tried_ms = config->now_ms();
    if (server->ssdp < 0) {
        ESP_LOGW("dlna", "cannot be discovered yet: no multicast");
    }
    return server;
}

void aka_dlna_server_close(aka_dlna_server_t *server)
{
    if (server == NULL) {
        return;
    }
    announce(server, false);
    for (size_t i = 0; i < AKA_DLNA_SERVER_CLIENTS; i++) {
        drop(&server->clients[i]);
    }
    for (size_t i = 0; i < AKA_DLNA_SERVER_SENDS; i++) {
        if (server->sends[i].used) {
            close(server->sends[i].fd);
        }
    }
    close(server->listener);
    if (server->ssdp >= 0) {
        close(server->ssdp);
    }
    release_buffers(server);
}

uint16_t aka_dlna_server_port(const aka_dlna_server_t *server)
{
    return server->port;
}
