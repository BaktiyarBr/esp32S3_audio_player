// Finding the server and asking it what plays.
#include "lyrion_query.h"

#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "lyrion_socket.h"
#include "lyrion_text.h"

#define QUERY_WAIT_MS 800
#define ASK_AGAIN_MS 1000

// A discovery reply: 'E' and then tag (4), length (1), value.
static uint16_t json_port(const uint8_t *reply, size_t len)
{
    size_t at = 1;
    while (at + 5 <= len) {
        const size_t n = reply[at + 4];
        if (at + 5 + n > len) {
            break;
        }
        if (memcmp(reply + at, "JSON", 4) == 0 && n > 0 && n <= 5) {
            char text[8] = {0};
            memcpy(text, reply + at + 5, n);
            const long port = strtol(text, NULL, 10);
            if (port > 0 && port <= UINT16_MAX) {
                return (uint16_t)port;
            }
        }
        at += 5 + n;
    }
    return LYRION_HTTP_PORT;
}

bool lyrion_net_discover(uint32_t wait_ms, lyrion_server_t *out)
{
    static const uint8_t QUESTION[] = "eNAME\0JSON\0";
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return false;
    }
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    const struct sockaddr_in all = {.sin_family = AF_INET,
                                    .sin_port = htons(LYRION_PORT),
                                    .sin_addr.s_addr = htonl(INADDR_BROADCAST)};
    bool found = false;
    for (uint32_t waited = 0; waited < wait_ms && !found; waited += ASK_AGAIN_MS) {
        sendto(fd, QUESTION, sizeof(QUESTION) - 1, 0, (const struct sockaddr *)&all,
               sizeof(all));
        if (!lyrion_socket_wait(fd, ASK_AGAIN_MS)) {
            continue;
        }
        uint8_t reply[256];
        struct sockaddr_in from = {0};
        socklen_t from_len = sizeof(from);
        const ssize_t n = recvfrom(fd, reply, sizeof(reply), 0, (struct sockaddr *)&from,
                                   &from_len);
        if (n > 0 && (reply[0] == 'E' || reply[0] == 'D')) {
            *out = (lyrion_server_t){.ip4 = from.sin_addr.s_addr,
                                     .port = LYRION_PORT,
                                     .http_port = json_port(reply, (size_t)n)};
            found = true;
        }
    }
    close(fd);
    return found;
}

bool lyrion_net_resolve(const char *host, uint32_t *ip4)
{
    const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *list = NULL;
    if (getaddrinfo(host, NULL, &hints, &list) != 0 || list == NULL) {
        return false;
    }
    *ip4 = ((const struct sockaddr_in *)list->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(list);
    return true;
}

static bool request(int fd, const uint8_t mac[LYRION_MAC_BYTES])
{
    char body[192];
    const int body_len = snprintf(
        body, sizeof(body),
        "{\"id\":1,\"method\":\"slim.request\",\"params\":["
        "\"%02x:%02x:%02x:%02x:%02x:%02x\",[\"status\",\"-\",1,\"tags:aldN\"]]}",
        mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    char head[160];
    const int head_len = snprintf(head, sizeof(head),
                                  "POST /jsonrpc.js HTTP/1.0\r\nHost: lyrion\r\n"
                                  "Content-Type: application/json\r\n"
                                  "Content-Length: %d\r\n\r\n",
                                  body_len);
    return lyrion_socket_send(fd, head, (size_t)head_len)
           && lyrion_socket_send(fd, body, (size_t)body_len);
}

// The whole reply, as far as it fits, terminated.
static void receive(int fd, char *reply, size_t size)
{
    size_t used = 0;
    while (used + 1 < size && lyrion_socket_wait(fd, QUERY_WAIT_MS)) {
        const ssize_t n = recv(fd, reply + used, size - 1 - used, 0);
        if (n <= 0) {
            break;
        }
        used += (size_t)n;
    }
    reply[used] = '\0';
}

bool lyrion_query_meta(const lyrion_server_t *server, const uint8_t mac[LYRION_MAC_BYTES],
                       lyrion_meta_t *out, char *reply, size_t size)
{
    *out = (lyrion_meta_t){0};
    const int fd = lyrion_socket_connect(server->ip4, server->http_port, QUERY_WAIT_MS);
    bool ok = fd >= 0 && request(fd, mac);
    if (ok) {
        receive(fd, reply, size);
        const char *json = strstr(reply, "\r\n\r\n");
        ok = json != NULL && lyrion_text_json_string(json, "title", out->title,
                                                     sizeof(out->title));
        if (ok) {
            lyrion_text_json_string(json, "artist", out->artist, sizeof(out->artist));
            lyrion_text_json_string(json, "album", out->album, sizeof(out->album));
            // Seconds, maybe with a fraction: thousandths of it are milliseconds.
            lyrion_text_json_milli(json, "duration", &out->duration_ms);
        }
    }
    if (fd >= 0) {
        close(fd);
    }
    return ok;
}
