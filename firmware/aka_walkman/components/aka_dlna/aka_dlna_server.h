// The sockets: an HTTP server for the control points, the NOTIFY requests to
// subscribers, and SSDP. One task calls aka_dlna_server_step() in a loop;
// nothing here waits for one peer, so a slow or silent one holds only its own
// place. Only hosts of the player's own subnet are answered. Plain sockets, so
// that the host tests run it over loopback.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dlna_http.h"

#define AKA_DLNA_SERVER_CLIENTS 4 // requests at once
#define AKA_DLNA_SERVER_SENDS 2   // NOTIFY requests at once
#define AKA_DLNA_REQUEST_MS 8000  // for the whole of a request to arrive
#define AKA_DLNA_SEND_MS 3000     // for a NOTIFY, or for a reply to be taken
#define AKA_DLNA_WAIT_MS 15000    // for a reply that waits for the player
#define AKA_DLNA_REPLY_BYTES (17 * 1024) // of a reply or a NOTIFY, head included
#define AKA_DLNA_SEARCHES 8       // search replies waiting to go out
#define AKA_DLNA_ANNOUNCE_MS (600u * 1000u)

typedef struct aka_dlna_server aka_dlna_server_t;

typedef struct {
    void *ctx;
    // A whole request from `peer`. Writes the whole reply to `out` and returns
    // its length. A reply that is to wait: sets *wait to a number that is not
    // 0, writes nothing and returns 0; aka_dlna_server_reply() sends it later.
    // 0 without *wait closes the connection.
    size_t (*request)(void *ctx, const aka_dlna_request_t *request, const char *body,
                      const unsigned char peer[4], char *out, size_t size, unsigned *wait);
    // A send that was given to aka_dlna_server_send() is over.
    void (*sent)(void *ctx, unsigned token, bool delivered);
} aka_dlna_handler_t;

typedef struct {
    uint32_t address; // the player's IPv4 address, network byte order
    uint32_t netmask; // likewise
    uint16_t port;    // of the HTTP server; 0 takes any free one (tests)
    const char *udn;  // "uuid:..."; kept, not copied
    void *(*alloc)(size_t bytes);
    void (*release)(void *memory);
    uint32_t (*now_ms)(void);
    uint32_t (*random)(void);
} aka_dlna_server_config_t;

// NULL without memory or if the port cannot be listened on. Without SSDP (no
// multicast) the server still runs.
aka_dlna_server_t *aka_dlna_server_open(const aka_dlna_server_config_t *config,
                                        const aka_dlna_handler_t *handler);
// Says goodbye and closes everything. NULL is allowed.
void aka_dlna_server_close(aka_dlna_server_t *server);
// Waits `wait_ms` at most for something to happen, and does what there is.
void aka_dlna_server_step(aka_dlna_server_t *server, uint32_t wait_ms);
uint16_t aka_dlna_server_port(const aka_dlna_server_t *server);

// The reply that `wait` stands for. It is dropped if that connection is gone.
void aka_dlna_server_reply(aka_dlna_server_t *server, unsigned wait, const char *data,
                           size_t len);
// Whether a NOTIFY can be taken now.
bool aka_dlna_server_can_send(const aka_dlna_server_t *server);
// Connects to ip:port and sends `data`; `token` comes back in `sent`. false: it
// cannot be taken (`sent` is then not called).
bool aka_dlna_server_send(aka_dlna_server_t *server, const unsigned char ip[4], uint16_t port,
                          const char *data, size_t len, unsigned token);
