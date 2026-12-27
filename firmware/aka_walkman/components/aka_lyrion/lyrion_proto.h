// SlimProto, the protocol between a Squeezebox player and Lyrion Music Server:
// reading what the server sends and building what the player answers. No I/O.
// Plain C, tested on the host.
//
// The server sends frames of a 2-byte length, a 4-byte opcode and the payload;
// the player sends a 4-byte opcode, a 4-byte length and the payload. All numbers
// are big endian. The layouts follow squeezelite's slimproto.h (GPL-3.0-or-later,
// see THIRD-PARTY-NOTICES).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LYRION_PORT 3483
#define LYRION_MAC_BYTES 6
#define LYRION_FRAME_MAX 4096  // of one server frame, without its length
#define LYRION_HEADER_MAX 2048 // of the HTTP request a strm 's' carries
#define LYRION_PACKET_MAX 640  // of a packet we build, the RESP excepted

typedef enum {
    LYRION_MSG_UNKNOWN,
    LYRION_MSG_MALFORMED,
    LYRION_MSG_STRM_START,   // 's'
    LYRION_MSG_STRM_PAUSE,   // 'p'
    LYRION_MSG_STRM_UNPAUSE, // 'u'
    LYRION_MSG_STRM_STOP,    // 'q'
    LYRION_MSG_STRM_FLUSH,   // 'f'
    LYRION_MSG_STRM_STATUS,  // 't'
    LYRION_MSG_STRM_SKIP,    // 'a'
    LYRION_MSG_CONT,
    LYRION_MSG_CODC,
    LYRION_MSG_AUDG,
    LYRION_MSG_AUDE,
    LYRION_MSG_SETD,
    LYRION_MSG_SERV,
} lyrion_msg_type_t;

// The codec letters of strm 's' and codc.
typedef struct {
    char format;     // 'f' FLAC, 'm' MP3, 'a' AAC, 'o' Ogg, 'u' Opus, 'p' PCM,
                     // 'l' ALAC, '?' to be told by codc
    char pcm_size;   // '0' 8 bit, '1' 16, '2' 24, '3' 32, '?' self-describing
    char pcm_rate;   // an index into a table, '?' self-describing
    char pcm_channels;
    char pcm_endian; // '0' big, '1' little, '?' self-describing
} lyrion_format_t;

typedef struct {
    lyrion_format_t format;
    uint8_t autostart;  // 0..3
    uint32_t threshold; // bytes to buffer before the start
    uint32_t output_threshold_ms;
    uint32_t ip4;  // network byte order; 0: the server's own
    uint16_t port; // host byte order
    const char *request; // the HTTP request, into the frame; not terminated
    size_t request_len;
} lyrion_start_t;

typedef struct {
    lyrion_msg_type_t type;
    lyrion_start_t start;   // STRM_START
    lyrion_format_t codec;  // CODC
    // STRM_PAUSE: 0, or for how many ms. STRM_UNPAUSE: at which of our
    // milliseconds, 0 for now. STRM_STATUS: the server's stamp, echoed as it is.
    // SERV: the other server's address, network byte order.
    uint32_t value;
    uint32_t gain_left;  // AUDG, 16.16 fixed point
    uint32_t gain_right; // AUDG
    bool gain_adjust;    // AUDG: false means unity gain
    uint8_t setd_id;     // SETD
    bool setd_query;     // SETD without data: tell us
    const char *setd_data;
    size_t setd_len;
    char opcode[5]; // of every message
} lyrion_msg_t;

// `frame` is what follows the length. `out` keeps pointers into it.
void lyrion_proto_parse(const uint8_t *frame, size_t len, lyrion_msg_t *out);

typedef struct {
    uint8_t mac[LYRION_MAC_BYTES];
    bool reconnect;
    uint64_t bytes_received;
    const char *capabilities;
} lyrion_hello_t;

typedef struct {
    const char *event; // 4 letters: "STMt", "STMs", ...
    uint32_t server_stamp;
    uint32_t stream_size;
    uint32_t stream_fill;
    uint64_t bytes_received;
    uint32_t output_size;
    uint32_t output_fill;
    uint32_t jiffies; // our milliseconds
    uint32_t elapsed_ms;
} lyrion_stat_t;

// Each writes one packet into `out` and returns its length, 0 if `size` is too
// small.
size_t lyrion_proto_helo(uint8_t *out, size_t size, const lyrion_hello_t *hello);
size_t lyrion_proto_stat(uint8_t *out, size_t size, const lyrion_stat_t *stat);
size_t lyrion_proto_dsco(uint8_t *out, size_t size, uint8_t reason);
// RESP and META: the header of a packet whose `payload_len` bytes follow it.
size_t lyrion_proto_resp_header(uint8_t *out, size_t size, size_t payload_len);
// SETD id 0: the player's name.
size_t lyrion_proto_setd_name(uint8_t *out, size_t size, const char *name);

// A key of the Squeezebox remote control, as pressed on the player: the server
// acts on it and tells the player what follows.
#define LYRION_IR_VOLUME_DOWN 0x768900ffu
#define LYRION_IR_VOLUME_UP 0x7689807fu
#define LYRION_IR_PREV 0x7689c03fu
#define LYRION_IR_NEXT 0x7689a05fu
#define LYRION_IR_PAUSE 0x768920dfu
#define LYRION_IR_PLAY 0x768910efu
size_t lyrion_proto_ir(uint8_t *out, size_t size, uint32_t jiffies, uint32_t code);

// The rate of a PCM rate letter, 0 if it names none.
uint32_t lyrion_proto_pcm_rate(char code);

// The server's linear gain (0x10000 is full) as a volume of 0..100 on the
// player's curve (0 is -80 dB, 30 is -30 dB, 100 is 0 dB). Never more than the
// gain asks for.
int lyrion_proto_gain_volume(uint32_t gain_left, uint32_t gain_right);
