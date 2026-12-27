// What the stream needs from the system: aka_stream_rtos.c and aka_stream_net.c
// on the board, a fake in the host tests.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream.h"
#include "aka_stream_url.h"

// PSRAM. NULL is allowed for free.
void *aka_stream_port_alloc(size_t bytes);
void aka_stream_port_free(void *memory);

uint32_t aka_stream_port_now_ms(void);
void aka_stream_port_sleep(uint32_t ms);

void *aka_stream_port_mutex_new(void); // NULL without memory
void aka_stream_port_mutex_delete(void *mutex);
void aka_stream_port_lock(void *mutex);
void aka_stream_port_unlock(void *mutex);

// Starts a task that calls aka_stream_core_step() until it returns false, then
// aka_stream_core_task_done(), and ends. false without memory.
bool aka_stream_port_start(aka_stream_t *stream);

// ---------------- the network ----------------

typedef struct aka_net aka_net_t;

#define AKA_NET_CLOSED 0
#define AKA_NET_WAIT (-1) // nothing yet
#define AKA_NET_ERROR (-2)

// Connects, with TLS for an https URL. AKA_STREAM_NO_ERROR, or why not.
aka_stream_error_t aka_stream_net_open(const aka_url_t *url, aka_net_t **out);
bool aka_stream_net_write(aka_net_t *net, const void *data, size_t len);
// The bytes read, or AKA_NET_CLOSED, _WAIT, _ERROR. Waits `timeout_ms` at most.
int aka_stream_net_read(aka_net_t *net, void *data, size_t len, uint32_t timeout_ms);
void aka_stream_net_close(aka_net_t *net); // NULL is allowed
