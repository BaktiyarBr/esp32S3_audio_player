// The client's task: finds the server, holds the connection and feeds the
// session. Its stack is in PSRAM; it writes neither flash nor NVS.
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "aka_settings.h"
#include "aka_snap_idf.h"
#include "aka_ui.h"
#include "aka_wifi.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mdns.h"

#define TAG AKA_SNAP_TAG
#define SERVICE "_snapcast"
#define US_PER_S 1000000
#define US_PER_MS 1000
#define RETRY_US (10LL * US_PER_S)    // between two attempts to connect
#define SILENCE_US (5LL * US_PER_S)   // no answer to a time request: it is gone
#define CONNECT_US (3LL * US_PER_S)
#define CONTROL_US (3LL * US_PER_S)
#define SEND_TIMEOUT_S 2
#define MDNS_TIMEOUT_MS 2000
#define MDNS_RESULTS 4
#define WAIT_MS 100                   // how soon a stop is seen while waiting
#define SELECT_US 5000
#define READS_PER_PASS 64             // then the tick gets its turn again
#define STATUS_REQUEST "{\"id\":1,\"jsonrpc\":\"2.0\",\"method\":\"Server.GetStatus\"}\r\n"

typedef struct {
    char host[AKA_SNAP_HOST_MAX]; // "": none
    char ip[16];
    uint16_t port;
} server_t;

// The message being read.
typedef struct {
    aka_snap_header_t header;
    size_t got; // header bytes, then payload bytes
    bool in_payload;
    int64_t received_us;
} incoming_t;

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static bool stopping(aka_snap_client_t *client)
{
    return atomic_load(&client->inbox->stop);
}

// ---------------- what other tasks asked for ----------------

static void take_inbox(aka_snap_client_t *client)
{
    for (unsigned n = atomic_exchange(&client->inbox->toggles, 0); n > 0; n--) {
        aka_snap_session_toggle(&client->session);
    }
    const bool audible = aka_snap_session_audible(&client->session);
    // The screen follows the local player while it is the one that is heard.
    if (atomic_exchange(&client->inbox->local_started, false) && !audible) {
        (void)aka_session_activate(NULL);
    }
    if (atomic_exchange(&client->inbox->local_refused, false) && audible) {
        const esp_err_t err = aka_ui_toast("Snapcast is playing: pause it first");
        if (err != ESP_OK) {
            ESP_LOGD(TAG, "toast rc=%s", esp_err_to_name(err));
        }
    }
}

// Waits until `until_us`, taking presses meanwhile. False: the mode ends.
static bool wait_until(aka_snap_client_t *client, int64_t until_us)
{
    while (!stopping(client) && now_us() < until_us) {
        vTaskDelay(pdMS_TO_TICKS(WAIT_MS));
        take_inbox(client);
    }
    return !stopping(client);
}

// ---------------- finding the server ----------------

static bool discover(server_t *server)
{
    mdns_result_t *results = NULL;
    const esp_err_t err =
        mdns_query_ptr(SERVICE, "_tcp", MDNS_TIMEOUT_MS, MDNS_RESULTS, &results);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "mdns rc=%s", esp_err_to_name(err));
        return false;
    }
    bool found = false;
    for (const mdns_result_t *result = results; result != NULL && !found; result = result->next) {
        for (const mdns_ip_addr_t *at = result->addr; at != NULL && !found; at = at->next) {
            if (at->addr.type != ESP_IPADDR_TYPE_V4) {
                continue;
            }
            snprintf(server->ip, sizeof(server->ip), IPSTR, IP2STR(&at->addr.u_addr.ip4));
            server->port = result->port;
            found = true;
        }
    }
    mdns_query_results_free(results);
    return found;
}

static bool resolve_name(server_t *server)
{
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *info = NULL;
    if (getaddrinfo(server->host, NULL, &hints, &info) != 0 || info == NULL) {
        return false;
    }
    const struct sockaddr_in *address = (const struct sockaddr_in *)info->ai_addr;
    const bool ok = inet_ntoa_r(address->sin_addr, server->ip, sizeof(server->ip)) != NULL;
    freeaddrinfo(info);
    return ok;
}

// The setting is read before every attempt, so a change needs no restart of the
// mode; mode_start() has read it once, so this is from RAM.
static bool find_server(server_t *server)
{
    char text[AKA_SNAP_HOST_MAX] = "";
    if (aka_settings_get_str(AKA_SNAP_SERVER_SETTING, text, sizeof(text)) != ESP_OK
        || aka_snap_parse_server(text, server->host, sizeof(server->host), &server->port)
               != ESP_OK) {
        ESP_LOGE(TAG, "ERR no server: bad %s", AKA_SNAP_SERVER_SETTING);
        return false;
    }
    if (server->host[0] == '\0') {
        return discover(server);
    }
    return resolve_name(server);
}

// ---------------- sockets ----------------

// A socket that is connecting, or -1.
static int begin_connect(const char *ip, uint16_t port)
{
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, ip, &address.sin_addr) != 1) {
        return -1;
    }
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        ESP_LOGW(TAG, "socket errno=%d", errno);
        return -1;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    if (connect(fd, (const struct sockaddr *)&address, sizeof(address)) != 0
        && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool writable(int fd, int64_t wait_us)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    struct timeval timeout = {.tv_sec = 0, .tv_usec = (suseconds_t)wait_us};
    return select(fd + 1, NULL, &set, NULL, &timeout) > 0;
}

static bool connected(int fd)
{
    int error = 0;
    socklen_t len = sizeof(error);
    return getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0;
}

// A blocking socket to the server, or -1.
static int connect_server(aka_snap_client_t *client, const server_t *server)
{
    const int fd = begin_connect(server->ip, server->port);
    if (fd < 0) {
        return -1;
    }
    const int64_t until = now_us() + CONNECT_US;
    while (!stopping(client) && now_us() < until) {
        if (!writable(fd, WAIT_MS * US_PER_MS)) {
            continue;
        }
        if (!connected(fd)) {
            break;
        }
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) & ~O_NONBLOCK);
        const struct timeval timeout = {.tv_sec = SEND_TIMEOUT_S};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        const int on = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
        return fd;
    }
    close(fd);
    return -1;
}

static esp_err_t send_all(void *ctx, const uint8_t *data, size_t len)
{
    const aka_snap_client_t *client = ctx;
    while (len > 0) {
        const int sent = send(client->socket, data, len, 0);
        if (sent <= 0) {
            return ESP_FAIL;
        }
        data += sent;
        len -= (size_t)sent;
    }
    return ESP_OK;
}

// ---------------- the stream's name ----------------

static void control_end(aka_snap_client_t *client)
{
    if (client->control >= 0) {
        close(client->control);
        client->control = -1;
    }
}

// Asks the control port for the stream's name. Without an answer, as from a
// server that has the port off, the screen says "Snapcast".
static void control_begin(aka_snap_client_t *client, const server_t *server)
{
    control_end(client);
    client->want_name = false;
    client->control = begin_connect(server->ip, AKA_SNAP_CONTROL_PORT);
    client->control_sent = false;
    client->control_len = 0;
    client->control_until_us = now_us() + CONTROL_US;
}

static void control_send(aka_snap_client_t *client)
{
    const int len = (int)strlen(STATUS_REQUEST);
    if (!connected(client->control)
        || send(client->control, STATUS_REQUEST, (size_t)len, 0) != len) {
        control_end(client);
        return;
    }
    client->control_sent = true;
}

// One line comes back. It names other clients of the server too: never logged.
static void control_read(aka_snap_client_t *client)
{
    const size_t room = sizeof(client->control_text) - client->control_len;
    const int got = recv(client->control, client->control_text + client->control_len, room, 0);
    if (got <= 0) {
        control_end(client);
        return;
    }
    client->control_len += (size_t)got;
    const char *end = memchr(client->control_text, '\n', client->control_len);
    if (end == NULL) {
        if (client->control_len == sizeof(client->control_text)) {
            control_end(client);
        }
        return;
    }
    char name[AKA_SNAP_NAME_MAX];
    if (aka_snap_find_stream(client->control_text, (size_t)(end - client->control_text),
                             client->mac, name, sizeof(name))) {
        aka_snap_session_name(&client->session, name);
    }
    control_end(client);
}

// ---------------- the connection ----------------

// Reads what has arrived of one message. 1: it is complete. 0: more is to come.
// -1: the connection is over.
static int read_some(aka_snap_client_t *client, incoming_t *in)
{
    const size_t want = in->in_payload ? in->header.size : AKA_SNAP_HEADER_BYTES;
    uint8_t *into = in->in_payload ? client->payload : client->header;
    if (want > in->got) {
        const int got = recv(client->socket, into + in->got, want - in->got, MSG_DONTWAIT);
        if (got == 0) {
            return -1;
        }
        if (got < 0) {
            return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1;
        }
        if (!in->in_payload && in->got == 0) {
            in->received_us = now_us();
        }
        in->got += (size_t)got;
        if (in->got < want) {
            return 0;
        }
    }
    if (in->in_payload) {
        return 1;
    }
    aka_snap_header_read(client->header, &in->header);
    if (in->header.size > AKA_SNAP_PAYLOAD_MAX) {
        ESP_LOGW(TAG, "message too large size=%u", (unsigned)in->header.size);
        return -1;
    }
    in->in_payload = true;
    in->got = 0;
    return in->header.size == 0 ? 1 : read_some(client, in);
}

// The last block of the output, to the sync loop.
static void take_tap(aka_snap_client_t *client)
{
    aka_snap_tap_t *tap = client->tap;
    portENTER_CRITICAL(&tap->lock);
    const aka_snap_tap_t seen = *tap;
    tap->fresh = false;
    portEXIT_CRITICAL(&tap->lock);
    if (seen.fresh) {
        aka_snap_session_measure(&client->session, seen.at_us, seen.before, seen.n);
    }
}

// Every message that has arrived. False: the connection is over.
static bool take_messages(aka_snap_client_t *client, incoming_t *in, int64_t *heard_us)
{
    for (int i = 0; i < READS_PER_PASS; i++) {
        const int state = read_some(client, in);
        if (state <= 0) {
            return state == 0;
        }
        *heard_us = now_us();
        if (aka_snap_session_message(&client->session, &in->header, client->payload,
                                     in->received_us)
            != ESP_OK) {
            return false;
        }
        in->got = 0;
        in->in_payload = false;
        aka_snap_session_tick(&client->session);
    }
    return true;
}

// Sleeps until there is something to read or to write, or a few ms.
static void wait_for_data(const aka_snap_client_t *client)
{
    fd_set reads;
    fd_set writes;
    FD_ZERO(&reads);
    FD_ZERO(&writes);
    FD_SET(client->socket, &reads);
    int highest = client->socket;
    if (client->control >= 0) {
        FD_SET(client->control, client->control_sent ? &reads : &writes);
        highest = client->control > highest ? client->control : highest;
    }
    struct timeval timeout = {.tv_sec = 0, .tv_usec = SELECT_US};
    if (select(highest + 1, &reads, &writes, NULL, &timeout) < 0) {
        vTaskDelay(1);
    }
}

static void serve_control(aka_snap_client_t *client, const server_t *server)
{
    if (client->want_name) {
        control_begin(client, server);
    }
    if (client->control < 0) {
        return;
    }
    if (now_us() > client->control_until_us) {
        control_end(client);
    } else if (!client->control_sent) {
        if (writable(client->control, 0)) {
            control_send(client);
        }
    } else {
        fd_set reads;
        FD_ZERO(&reads);
        FD_SET(client->control, &reads);
        struct timeval none = {0};
        if (select(client->control + 1, &reads, NULL, NULL, &none) > 0) {
            control_read(client);
        }
    }
}

// Until the server is lost or the mode ends.
static void serve(aka_snap_client_t *client, const server_t *server)
{
    incoming_t in = {0};
    int64_t heard_us = now_us();
    if (aka_snap_session_connected(&client->session, client->mac,
                                   esp_app_get_description()->version)
        != ESP_OK) {
        return;
    }
    while (!stopping(client) && now_us() - heard_us < SILENCE_US) {
        wait_for_data(client);
        take_tap(client);
        take_inbox(client);
        if (!take_messages(client, &in, &heard_us)) {
            return;
        }
        serve_control(client, server);
        aka_snap_session_tick(&client->session);
    }
}

// ---------------- the task ----------------

// Which of the failures has been said, so that the log is not filled with them.
typedef struct {
    bool no_wifi;
    bool no_server;
    bool refused;
} said_t;

// One attempt: find, connect and serve.
static void attempt(aka_snap_client_t *client, said_t *said)
{
    server_t server = {0};
    if (!find_server(&server)) {
        if (!said->no_server && !stopping(client)) {
            ESP_LOGE(TAG, "ERR no server: none found, set %s", AKA_SNAP_SERVER_SETTING);
            said->no_server = true;
        }
        return;
    }
    client->socket = connect_server(client, &server);
    if (client->socket < 0) {
        if (!said->refused && !stopping(client)) {
            ESP_LOGW(TAG, "no connection to server=%s:%u", server.ip, (unsigned)server.port);
            said->refused = true;
        }
        return;
    }
    *said = (said_t){0};
    ESP_LOGI(TAG, "connected server=%s:%u", server.ip, (unsigned)server.port);
    aka_wifi_streaming(true);
    serve(client, &server);
    aka_wifi_streaming(false);
    control_end(client);
    aka_snap_session_disconnected(&client->session);
    close(client->socket);
    client->socket = -1;
    if (!stopping(client)) {
        ESP_LOGW(TAG, "server lost");
    }
}

void aka_snap_task(void *arg)
{
    aka_snap_client_t *client = arg;
    client->session.host.send = send_all;
    said_t said = {0};
    int64_t wifi_since = now_us();
    while (!stopping(client)) {
        take_inbox(client);
        if (!aka_wifi_is_up()) {
            if (!said.no_wifi && now_us() - wifi_since > 3 * RETRY_US) {
                ESP_LOGW(TAG, "waiting for wi-fi");
                said.no_wifi = true;
            }
            (void)wait_until(client, now_us() + WAIT_MS * US_PER_MS);
            continue;
        }
        const int64_t began = now_us();
        attempt(client, &said);
        wifi_since = now_us();
        // A lost server is tried again 10 s after it went; a failed attempt 10 s
        // after it began.
        const int64_t from = said.no_server || said.refused ? began : wifi_since;
        (void)wait_until(client, from + RETRY_US);
    }
    xSemaphoreGive(client->done);
    vTaskSuspend(NULL);
}
