// One connection to an MPD server: greeting, password, commands, idle. One task
// uses it. Plain C, tested on the host over a fake or a real socket.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_mpd_proto.h"

#define AKA_MPD_LINE_BYTES 2048 // of a reply line; a longer one is cut
#define AKA_MPD_INPUT_BYTES 1460
#define AKA_MPD_ERROR_BYTES 128
#define AKA_MPD_CONNECT_MS 3000
#define AKA_MPD_REPLY_MS 3000 // of silence while a reply is due
#define AKA_MPD_LINE_MS_MAX 8000 // for one line, however it trickles
#define AKA_MPD_REPLY_MS_MAX 30000 // for a whole reply, however long

typedef enum {
    AKA_MPD_OK,
    AKA_MPD_ACK,  // refused: `error` says why
    AKA_MPD_LOST, // the connection is gone and closed
} aka_mpd_result_t;

typedef struct {
    bool open;
    bool idling; // `idle` was sent and its OK has not come
    size_t have; // bytes in `input`
    size_t at;   // the next one of them
    size_t length; // of the line that is being read
    char version[16];
    char error[AKA_MPD_ERROR_BYTES]; // of the last ACK
    char input[AKA_MPD_INPUT_BYTES];
    char line[AKA_MPD_LINE_BYTES];
} aka_mpd_conn_t;

// One `key: value` of a reply.
typedef void (*aka_mpd_pair_fn)(void *ctx, const char *key, const char *value);

// `password` may be empty. After AKA_MPD_ACK (a wrong password) and
// AKA_MPD_LOST nothing is open.
aka_mpd_result_t aka_mpd_conn_open(aka_mpd_conn_t *conn, const char *host, uint16_t port,
                                   const char *password);
// Sends a command line and reads the reply; `pair` may be NULL. Ends an idle
// first.
aka_mpd_result_t aka_mpd_conn_run(aka_mpd_conn_t *conn, const char *command,
                                  aka_mpd_pair_fn pair, void *ctx);
// Asks the server to say when something changes; returns at once.
aka_mpd_result_t aka_mpd_conn_idle(aka_mpd_conn_t *conn);
// Without waiting: true once the idle is over (something changed, or the
// connection was lost, which `open` tells).
bool aka_mpd_conn_changed(aka_mpd_conn_t *conn);
void aka_mpd_conn_close(aka_mpd_conn_t *conn);

// ---------------- the socket: aka_mpd_rtos.c, or a test ----------------

bool aka_mpd_port_connect(const char *host, uint16_t port, uint32_t timeout_ms);
// How many bytes came; 0: none within the time; -1: the connection is gone.
int aka_mpd_port_recv(char *data, size_t size, uint32_t timeout_ms);
bool aka_mpd_port_send(const char *data, size_t length);
void aka_mpd_port_close(void);
uint32_t aka_mpd_port_now_ms(void);
// The mode is being left: a reply that is being read is given up.
bool aka_mpd_port_quitting(void);
