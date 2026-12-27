// Small socket helpers with time limits, for lwIP and the host alike.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LYRION_SEND_WAIT_MS 2000

// A connected TCP socket, or -1 if it did not connect in time.
int lyrion_socket_connect(uint32_t ip4, uint16_t port, uint32_t wait_ms);
// All of it, or false.
bool lyrion_socket_send(int fd, const void *data, size_t len);
// Whether `fd` has something to read within `wait_ms`.
bool lyrion_socket_wait(int fd, uint32_t wait_ms);
