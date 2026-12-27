// What the two board files of aka_snapcast share: the client's task
// (aka_snap_net.c) and the mode that starts and stops it (aka_snap_mode.c).
#pragma once

#include <stdatomic.h>

#include "aka_snap_session.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define AKA_SNAP_HOST_MAX 64
#define AKA_SNAP_SERVER_SETTING "snapcast_server"
#define AKA_SNAP_STATUS_MAX (64 * 1024) // the answer to Server.GetStatus

// What other tasks tell the client's task. In internal RAM, as are the tap and
// the semaphore: locks and atomics do not belong in PSRAM.
typedef struct {
    atomic_bool stop;
    atomic_uint toggles;    // play/pause presses not yet taken
    atomic_bool local_started;
    atomic_bool local_refused; // the player could not open the output
    atomic_bool link_lost;     // since the last mDNS search began
} aka_snap_inbox_t;

// The last block that went past the tap; behind `lock`.
typedef struct {
    portMUX_TYPE lock;
    int64_t at_us;
    uint64_t before; // frames since the output was opened
    uint64_t total;
    size_t n;
    bool fresh;
} aka_snap_tap_t;

typedef struct {
    char host[AKA_SNAP_HOST_MAX]; // "": to be searched for
    char ip[16];
    uint16_t port;
} aka_snap_server_t;

// The server of the setting, or one that mDNS finds. False: none now.
bool aka_snap_find_server(aka_snap_inbox_t *inbox, aka_snap_server_t *server);

// All the rest, in PSRAM from the start of the mode to its end.
typedef struct {
    aka_snap_session_t session;
    aka_snap_inbox_t *inbox;
    aka_snap_tap_t *tap;
    int socket; // the connection, -1 without one
    char mac[AKA_SNAP_MAC_TEXT];
    aka_session_t *screen; // the now-playing session
    aka_session_info_t info;
    SemaphoreHandle_t done;
    // The question for the stream's name, to the control port.
    bool want_name;
    int control; // socket, -1 when nothing is being asked
    bool control_sent;
    int64_t control_until_us;
    size_t control_len;
    char control_text[AKA_SNAP_STATUS_MAX];
    uint8_t header[AKA_SNAP_HEADER_BYTES];
    uint8_t payload[AKA_SNAP_PAYLOAD_MAX];
} aka_snap_client_t;

// The client's task; gives client->done when it has ended, then waits to be
// deleted.
void aka_snap_task(void *arg);
// The output of the player's audio engine, and the tap on it.
aka_snap_out_t aka_snap_audio_out(void);
void aka_snap_audio_tap(void *ctx, const int32_t *frames, size_t n);
