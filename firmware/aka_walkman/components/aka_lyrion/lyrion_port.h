// What the protocol's state machine (lyrion_core.c) asks of the outside: the
// server connection, the audio stream, the decoder, the player. The board's
// side is lyrion_net.c, lyrion_decode.c and lyrion_rtos.c; the host tests have
// their own. All calls come from the network task.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_session.h"
#include "lyrion_proto.h"

typedef struct {
    bool open;          // asked for and not closed
    bool headers;       // the response's header is in
    const char *header; // and this is it, valid until the next open
    size_t header_len;
    bool done;       // every byte is in
    bool failed;     // no connection, or it broke
    uint64_t bytes;  // of the body, so far
    uint32_t fill;   // of the buffer
    uint32_t size;
} lyrion_stream_t;

typedef enum {
    LYRION_DECODE_OK,
    LYRION_DECODE_UNSUPPORTED,
    LYRION_DECODE_NO_MEMORY,
    LYRION_DECODE_DAMAGED,
} lyrion_decode_error_t;

typedef struct {
    uint32_t serial; // of the last track that was started
    bool opened;     // its format is known and the output takes it
    bool done;       // all of it is in the output, or it failed
    lyrion_decode_error_t error;
    uint32_t rate;
    uint8_t bits;
    uint32_t duration_ms;   // 0 if unknown
    uint32_t heard_serial;  // of the track that is heard, 0 before the first
    uint32_t elapsed_ms;    // of that track
    uint32_t buffered_ms;   // decoded and not yet heard
    bool drained;           // nothing is left to hear
    uint32_t underruns;     // of the output, since boot
} lyrion_decode_t;

typedef struct {
    char title[AKA_SESSION_TEXT_MAX];
    char artist[AKA_SESSION_TEXT_MAX];
    char album[AKA_SESSION_TEXT_MAX];
    uint32_t duration_ms;
} lyrion_meta_t;

uint32_t lyrion_port_now_ms(void);
// To the server. A failure shows as a lost connection.
void lyrion_port_send(const void *data, size_t len);

// Connects to the stream's server (ip4 0: the one we are connected to), sends
// the request and fills the buffer. Whatever was open is closed first. With
// `wait`, only the header is read until lyrion_port_stream_continue().
void lyrion_port_stream_open(uint32_t ip4, uint16_t port, const char *request, size_t len,
                             bool wait);
// `icy_interval`: bytes of sound between the titles woven into a radio stream,
// which are taken out; 0: none.
void lyrion_port_stream_continue(uint32_t icy_interval);
// Only while no decoder reads the stream.
void lyrion_port_stream_close(void);
void lyrion_port_stream_status(lyrion_stream_t *out);

// Takes the audio output from the local player and makes this source the active
// session. Called before anything is played.
void lyrion_port_take_output(void);
// Decodes the stream that is open, after what the output still holds.
void lyrion_port_decode_start(uint32_t serial, const lyrion_format_t *format);
// Returns when the decoder has let go of the stream. `flush`: what is not heard
// yet is dropped; without it the output is not touched at all.
void lyrion_port_decode_stop(bool flush);
void lyrion_port_decode_pause(bool on);
void lyrion_port_decode_skip(uint32_t ms);
void lyrion_port_decode_status(lyrion_decode_t *out);

int lyrion_port_volume(void); // 0..100
void lyrion_port_set_volume(int volume);
void lyrion_port_publish(const aka_session_info_t *info);
// Asks the server what it is playing for this player; false if it will not say.
// May take up to a second.
bool lyrion_port_meta(const uint8_t mac[LYRION_MAC_BYTES], lyrion_meta_t *out);
