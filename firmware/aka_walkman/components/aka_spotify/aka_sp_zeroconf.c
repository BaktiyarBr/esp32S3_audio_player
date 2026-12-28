#include <errno.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "aka_sp_mem.h"
#include "aka_sp_text.h"
#include "aka_sp_zeroconf.h"

#define RECEIVE_SLICE_MS 200
#define SEND_TIMEOUT_S 1
#define BACKLOG 2
#define ACTION_BYTES 16
#define KEY_TEXT_BYTES AKA_SP_BASE64_SIZE(AKA_SP_DH_BYTES)
#define ESCAPED_NAME_BYTES (AKA_SP_NAME_MAX * 6)
#define PREFIX_BYTES 160 // of the answer's HTTP head
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct {
    bool post;
    bool get;
    const char *path;
    size_t path_len;
    const char *query;
    size_t query_len;
    const char *body;
    size_t body_len;
} request_t;

static atomic_bool quitting;

void aka_sp_zc_quit(bool value)
{
    atomic_store(&quitting, value);
}

// The offset behind the empty line that ends the header, or 0.
static size_t header_end(const char *data, size_t len)
{
    for (size_t i = 0; i + 4 <= len; i++) {
        if (memcmp(data + i, "\r\n\r\n", 4) == 0) {
            return i + 4;
        }
    }
    return 0;
}

// The body's length as the header says it, 0 without one, or a negated status.
static int content_length(const char *head, size_t len)
{
    static const char NAME[] = "content-length:";
    static const char CODING[] = "transfer-encoding:";
    int length = 0;
    bool seen = false;
    for (size_t i = 0; i + 1 < len; i++) {
        if (head[i] != '\r' || head[i + 1] != '\n') {
            continue;
        }
        const char *line = head + i + 2;
        const size_t left = len - i - 2;
        if (left >= sizeof(CODING) - 1 && strncasecmp(line, CODING, sizeof(CODING) - 1) == 0) {
            return -400; // chunks are not taken
        }
        if (left < sizeof(NAME) - 1 || strncasecmp(line, NAME, sizeof(NAME) - 1) != 0) {
            continue;
        }
        if (seen) {
            return -400;
        }
        seen = true;
        size_t at = sizeof(NAME) - 1;
        while (at < left && (line[at] == ' ' || line[at] == '\t')) {
            at++;
        }
        size_t digits = 0;
        while (at < left && line[at] >= '0' && line[at] <= '9') {
            length = length * 10 + (line[at++] - '0');
            digits++;
            if (length > AKA_SP_ZC_BODY_MAX) {
                return -413;
            }
        }
        while (at < left && (line[at] == ' ' || line[at] == '\t')) {
            at++;
        }
        if (digits == 0 || at >= left || line[at] != '\r') {
            return -400;
        }
    }
    return length;
}

int aka_sp_zc_length(const char *request, size_t len)
{
    const size_t head = header_end(request, len);
    if (head == 0) {
        return len >= AKA_SP_ZC_HEADER_MAX ? -413 : 0;
    }
    if (head > AKA_SP_ZC_HEADER_MAX) {
        return -413;
    }
    const int body = content_length(request, head);
    if (body < 0) {
        return body;
    }
    const size_t total = head + (size_t)body;
    return len >= total ? (int)total : 0;
}

// Splits a whole request; false if its first line is not one.
static bool split(const char *data, size_t len, request_t *out)
{
    *out = (request_t){0};
    const char *line_end = memchr(data, '\r', len);
    if (line_end == NULL) {
        return false;
    }
    const char *space = memchr(data, ' ', (size_t)(line_end - data));
    if (space == NULL) {
        return false;
    }
    out->get = space - data == 3 && memcmp(data, "GET", 3) == 0;
    out->post = space - data == 4 && memcmp(data, "POST", 4) == 0;
    const char *path = space + 1;
    const char *path_end = memchr(path, ' ', (size_t)(line_end - path));
    if (path_end == NULL || line_end - path_end < 8 || memcmp(path_end + 1, "HTTP/1.", 7) != 0) {
        return false;
    }
    const char *mark = memchr(path, '?', (size_t)(path_end - path));
    out->path = path;
    out->path_len = (size_t)((mark != NULL ? mark : path_end) - path);
    out->query = mark != NULL ? mark + 1 : path_end;
    out->query_len = (size_t)(path_end - out->query);
    const size_t head = header_end(data, len);
    out->body = data + head;
    out->body_len = len - head;
    return head > 0;
}

static size_t answer(char *out, size_t size, const char *status, const char *json)
{
    const int n = snprintf(out, size,
                           "HTTP/1.1 %s\r\nContent-Type: application/json\r\n"
                           "Content-Length: %u\r\nConnection: close\r\n\r\n%s",
                           status, (unsigned)strlen(json), json);
    return n > 0 && (size_t)n < size ? (size_t)n : 0;
}

static size_t refuse(char *out, size_t size, const char *status)
{
    return answer(out, size, status,
                  "{\"status\":102,\"statusString\":\"ERROR-BAD-REQUEST\",\"spotifyError\":0}");
}

static size_t tell(const aka_sp_identity_t *identity, char *out, size_t size)
{
    char key[KEY_TEXT_BYTES];
    char name[ESCAPED_NAME_BYTES];
    if (aka_sp_base64_encode(identity->public_key, sizeof(identity->public_key), key, sizeof(key))
            == 0
        || !aka_sp_json_escape(identity->device_name, name, sizeof(name))) {
        return 0;
    }
    // The answer is put together behind the room that its HTTP head needs.
    if (size <= PREFIX_BYTES) {
        return 0;
    }
    char *json = out + PREFIX_BYTES;
    const size_t room = size - PREFIX_BYTES;
    const int n =
        snprintf(json, room,
                 "{\"status\":101,\"statusString\":\"OK\",\"spotifyError\":0,\"version\":\"2.7.1\","
                 "\"libraryVersion\":\"1.0.0\",\"accountReq\":\"PREMIUM\","
                 "\"brandDisplayName\":\"aka\",\"modelDisplayName\":\"%s\",\"voiceSupport\":\"NO\","
                 "\"availability\":\"\",\"productID\":0,\"tokenType\":\"default\","
                 "\"groupStatus\":\"NONE\",\"resolverVersion\":\"0\","
                 "\"scope\":\"streaming,client-authorization-universal\",\"activeUser\":\"\","
                 "\"deviceID\":\"%s\",\"remoteName\":\"%s\",\"publicKey\":\"%s\","
                 "\"deviceType\":\"SPEAKER\"}",
                 name, identity->device_id, name, key);
    if (n <= 0 || (size_t)n >= room) {
        return 0;
    }
    char head[PREFIX_BYTES];
    const int h = snprintf(head, sizeof(head),
                           "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                           "Content-Length: %d\r\nConnection: close\r\n\r\n",
                           n);
    if (h <= 0 || (size_t)h >= sizeof(head)) {
        return 0;
    }
    memmove(out + h, json, (size_t)n);
    memcpy(out, head, (size_t)h);
    return (size_t)h + (size_t)n;
}

typedef struct {
    char action[ACTION_BYTES];
    char user[AKA_SP_USER_MAX];
    char blob[AKA_SP_BLOB_TEXT_MAX];
    char client[KEY_TEXT_BYTES];
    uint8_t peer[AKA_SP_DH_BYTES];
    uint8_t shared[AKA_SP_DH_BYTES];
} form_t;

static bool take_user(const aka_sp_identity_t *identity, const request_t *request, form_t *form,
                      aka_sp_creds_t *creds)
{
    const char *body = request->body;
    const size_t len = request->body_len;
    size_t peer_len = 0;
    size_t shared_len = 0;
    return aka_sp_form_value(body, len, "action", form->action, sizeof(form->action))
           && strcmp(form->action, "addUser") == 0
           && aka_sp_form_value(body, len, "userName", form->user, sizeof(form->user))
           && aka_sp_form_value(body, len, "blob", form->blob, sizeof(form->blob))
           && aka_sp_form_value(body, len, "clientKey", form->client, sizeof(form->client))
           && aka_sp_base64_decode(form->client, strlen(form->client), form->peer,
                                   sizeof(form->peer), &peer_len)
           && aka_sp_dh_shared(identity->secret, form->peer, peer_len, form->shared, &shared_len)
           && aka_sp_blob_decode(form->shared, shared_len, form->blob, form->user,
                                 identity->device_id, creds);
}

size_t aka_sp_zc_respond(const aka_sp_identity_t *identity, const char *data, size_t len, char *out,
                         size_t size, aka_sp_creds_t *creds, bool *got)
{
    *got = false;
    request_t request;
    if (!split(data, len, &request)) {
        return refuse(out, size, "400 Bad Request");
    }
    if (request.path_len != sizeof(AKA_SP_ZC_PATH) - 1
        || memcmp(request.path, AKA_SP_ZC_PATH, request.path_len) != 0) {
        return refuse(out, size, "404 Not Found");
    }
    if (request.get) {
        char action[ACTION_BYTES];
        const bool info = aka_sp_form_value(request.query, request.query_len, "action", action,
                                            sizeof(action))
                          && strcmp(action, "getInfo") == 0;
        return info ? tell(identity, out, size) : refuse(out, size, "400 Bad Request");
    }
    if (!request.post) {
        return refuse(out, size, "405 Method Not Allowed");
    }
    form_t *form = aka_sp_calloc(1, sizeof(*form)); // too big for the stack
    if (form == NULL) {
        return refuse(out, size, "503 Service Unavailable");
    }
    *got = take_user(identity, &request, form, creds);
    memset(form, 0, sizeof(*form));
    free(form);
    if (!*got) {
        return refuse(out, size, "400 Bad Request");
    }
    return answer(out, size, "200 OK",
                  "{\"status\":101,\"statusString\":\"OK\",\"spotifyError\":0}");
}

int aka_sp_zc_listen(uint16_t *port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    const int on = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(*port)};
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    socklen_t size = sizeof(address);
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0 || listen(fd, BACKLOG) != 0
        || getsockname(fd, (struct sockaddr *)&address, &size) != 0) {
        close(fd);
        return -1;
    }
    *port = ntohs(address.sin_port);
    return fd;
}

static uint32_t now_ms(void)
{
    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)((uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u);
}

static void set_timeout(int fd, int option, uint32_t ms)
{
    const struct timeval wait = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    (void)setsockopt(fd, SOL_SOCKET, option, &wait, sizeof(wait));
}

static void send_all(int fd, const char *data, size_t len)
{
    const uint32_t since = now_ms();
    while (len > 0 && now_ms() - since < AKA_SP_ZC_CLIENT_MS) {
        const ssize_t sent = send(fd, data, len, MSG_NOSIGNAL);
        if (sent <= 0) {
            return;
        }
        data += sent;
        len -= (size_t)sent;
    }
}

// Reads one request: its length, a negated status, or 0 if the client went
// away or took too long.
static int receive(int fd, char *request)
{
    const uint32_t since = now_ms();
    size_t len = 0;
    while (!atomic_load(&quitting) && now_ms() - since < AKA_SP_ZC_CLIENT_MS
           && len < AKA_SP_ZC_REQUEST_MAX) {
        const ssize_t got = recv(fd, request + len, AKA_SP_ZC_REQUEST_MAX - len, 0);
        if (got == 0) {
            return 0;
        }
        if (got < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                return 0;
            }
            continue;
        }
        len += (size_t)got;
        const int whole = aka_sp_zc_length(request, len);
        if (whole != 0) {
            return whole;
        }
    }
    return 0;
}

bool aka_sp_zc_serve(int listener, const aka_sp_identity_t *identity, uint32_t wait_ms,
                     char *request, aka_sp_creds_t *creds)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(listener, &set);
    struct timeval wait = {.tv_sec = wait_ms / 1000, .tv_usec = (wait_ms % 1000) * 1000};
    if (select(listener + 1, &set, NULL, NULL, &wait) <= 0) {
        return false;
    }
    const int fd = accept(listener, NULL, NULL);
    if (fd < 0) {
        return false;
    }
    set_timeout(fd, SO_RCVTIMEO, RECEIVE_SLICE_MS);
    set_timeout(fd, SO_SNDTIMEO, SEND_TIMEOUT_S * 1000);
    bool got = false;
    const int len = receive(fd, request);
    if (len != 0) {
        char *out = aka_sp_malloc(AKA_SP_ZC_RESPONSE_MAX);
        if (out != NULL) {
            const size_t n = len > 0 ? aka_sp_zc_respond(identity, request, (size_t)len, out,
                                                         AKA_SP_ZC_RESPONSE_MAX, creds, &got)
                                     : refuse(out, AKA_SP_ZC_RESPONSE_MAX,
                                              len == -413 ? "413 Content Too Large"
                                                          : "400 Bad Request");
            send_all(fd, out, n);
            free(out);
        }
    }
    memset(request, 0, AKA_SP_ZC_REQUEST_MAX);
    (void)shutdown(fd, SHUT_RDWR);
    close(fd);
    return got;
}
