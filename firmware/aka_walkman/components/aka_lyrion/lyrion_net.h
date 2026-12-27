// The sockets: the control connection, the stream, finding the server and asking
// it what plays. BSD sockets (lwIP's on the board), so the host can run it
// against tools/fake_lms.py. Implements the server and stream calls of
// lyrion_port.h; one task uses it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lyrion_core.h"
#include "lyrion_ring.h"

#define LYRION_HTTP_PORT 9000 // the server's web and JSON port, unless it says

typedef struct lyrion_net lyrion_net_t;

typedef struct {
    uint32_t ip4; // network byte order
    uint16_t port;
    uint16_t http_port;
} lyrion_server_t;

// How much memory lyrion_net_init() wants.
size_t lyrion_net_bytes(void);
// The one instance, in `memory`; the stream goes into `ring`.
lyrion_net_t *lyrion_net_init(void *memory, lyrion_ring_t *ring);

// Asks the local network for a server, waiting up to `wait_ms`.
bool lyrion_net_discover(uint32_t wait_ms, lyrion_server_t *out);
// The address of a host name or a dotted address.
bool lyrion_net_resolve(const char *host, uint32_t *ip4);

// The control connection. Gives up after a few seconds.
bool lyrion_net_connect(lyrion_net_t *net, const lyrion_server_t *server);
// Waits up to `wait_ms` for the server or the stream and handles what came.
// false: the connection is lost.
bool lyrion_net_poll(lyrion_net_t *net, lyrion_core_t *core, uint32_t wait_ms);
void lyrion_net_disconnect(lyrion_net_t *net);
