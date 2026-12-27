// The player's side of one connection to the server: what each message and each
// event of the stream and decoder does. One task calls it. Plain C, tested on
// the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lyrion_port.h"
#include "lyrion_volume.h"

#define LYRION_PLAYER_NAME_MAX 64 // with the terminator

typedef enum {
    LYRION_KEY_PLAY_PAUSE,
    LYRION_KEY_NEXT,
    LYRION_KEY_PREV,
    LYRION_KEY_VOLUME, // already set at the player; value: 1 up, -1 down
} lyrion_key_t;

typedef struct {
    // Kept over connections.
    uint8_t mac[LYRION_MAC_BYTES];
    char name[LYRION_PLAYER_NAME_MAX];
    uint32_t serial;    // of the last track asked for
    uint64_t received;  // bytes of earlier streams
    bool was_connected; // HELO says "again"
    lyrion_volume_t volume;
    // Of this connection and its track.
    bool connected;
    bool loaded;  // a stream has been asked for and not stopped
    bool heard;   // the server was told that playback is under way
    bool paused;
    lyrion_format_t format;
    uint8_t autostart;
    uint32_t threshold;
    bool answered;  // RESP is sent
    bool buffered;  // STMl is sent
    bool decoding;  // the decoder has this track
    bool told_done; // STMd
    bool told_ran_dry;
    bool told_failed;
    bool told_closed; // DSCO
    bool released;    // unpause has come (autostart 0)
    uint32_t heard_serial;
    uint32_t resume_at_ms; // after a timed pause; 0: none
    uint32_t stat_ms;      // when the last timer STAT went
    uint32_t stats_ms;     // when the last underrun line was logged
    uint32_t underruns_at_start;
    uint32_t ir_ms;        // the stamp of the last remote key
    uint32_t redirect_ip4; // the server asked us to move there
    aka_session_info_t info;
} lyrion_core_t;

void lyrion_core_init(lyrion_core_t *core, const uint8_t mac[LYRION_MAC_BYTES]);
// The connection is up: says hello.
void lyrion_core_connected(lyrion_core_t *core);
// The connection is gone: stops.
void lyrion_core_lost(lyrion_core_t *core);
// A frame of the server, without its length.
void lyrion_core_message(lyrion_core_t *core, const uint8_t *frame, size_t len);
// Called often (every few tens of milliseconds), connected or not.
void lyrion_core_tick(lyrion_core_t *core);
void lyrion_core_key(lyrion_core_t *core, lyrion_key_t key, int value);
// The local player has started and has the output now.
void lyrion_core_yield(lyrion_core_t *core);
// On leaving the mode: stops, and takes back what the server did to the volume.
void lyrion_core_leave(lyrion_core_t *core);
