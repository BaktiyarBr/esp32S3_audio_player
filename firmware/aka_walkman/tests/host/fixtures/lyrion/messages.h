// Server messages for the aka_lyrion host tests, without their 2-byte length.
// Written from the layout in squeezelite's slimproto.h (see
// THIRD-PARTY-NOTICES); no capture of a real server was available.
#pragma once

#include <stdint.h>

#define LYRION_REQUEST "GET /stream.mp3?player=x HTTP/1.0\r\n\r\n"

// strm 's', FLAC, autostart 1, threshold 4 KB, the server's own address, port 9000.
static const uint8_t FIX_STRM_FLAC[] = {
    's', 't', 'r', 'm', 's', '1', 'f', '?', '?', '?', '?', 4, 0, 0, '0', 0, 0, 0,
    0,   1,   0,   0,   0x23, 0x28, 0, 0, 0, 0,
    'G', 'E', 'T', ' ', '/', ' ', 'H', 'T', 'T', 'P', '/', '1', '.', '0',
    '\r', '\n', '\r', '\n'};

// strm 's', raw PCM: 16 bit, 44.1 kHz, stereo, little endian, autostart 0.
static const uint8_t FIX_STRM_PCM[] = {
    's', 't', 'r', 'm', 's', '0', 'p', '1', '3', '2', '1', 0, 0, 0, '0', 0, 0, 0,
    0,   0,   0,   0,   0x23, 0x28, 0, 0, 0, 0,
    'G', 'E', 'T', ' ', '/', ' ', 'H', 'T', 'T', 'P', '/', '1', '.', '0',
    '\r', '\n', '\r', '\n'};

#define FIX_STRM(command, value)                                                        \
    {                                                                                   \
        's', 't', 'r', 'm', command, '0', 'm', '?', '?', '?', '?', 0, 0, 0, '0', 0, 0,  \
            0, (uint8_t)((value) >> 24), (uint8_t)((value) >> 16),                      \
            (uint8_t)((value) >> 8), (uint8_t)(value), 0, 0, 0, 0, 0, 0                 \
    }

static const uint8_t FIX_STRM_STOP[] = FIX_STRM('q', 0);
static const uint8_t FIX_STRM_PAUSE[] = FIX_STRM('p', 0);
static const uint8_t FIX_STRM_UNPAUSE[] = FIX_STRM('u', 0);
static const uint8_t FIX_STRM_STATUS[] = FIX_STRM('t', 0x01020304u);

// audg with `adjust` on and the same 16.16 gain for both channels.
#define FIX_AUDG(gain)                                                                  \
    {                                                                                   \
        'a', 'u', 'd', 'g', 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, (uint8_t)((gain) >> 24),      \
            (uint8_t)((gain) >> 16), (uint8_t)((gain) >> 8), (uint8_t)(gain),           \
            (uint8_t)((gain) >> 24), (uint8_t)((gain) >> 16), (uint8_t)((gain) >> 8),   \
            (uint8_t)(gain)                                                             \
    }

static const uint8_t FIX_AUDG_FULL[] = FIX_AUDG(0x00010000u);  // 0 dB
static const uint8_t FIX_AUDG_QUIET[] = FIX_AUDG(0x00000148u); // about -46 dB

static const uint8_t FIX_SETD_ASK[] = {'s', 'e', 't', 'd', 0};
static const uint8_t FIX_SETD_NAME[] = {'s', 'e', 't', 'd', 0, 'D', 'e', 'n', 0};
static const uint8_t FIX_CONT[] = {'c', 'o', 'n', 't', 0, 0, 0x20, 0, 0};
static const uint8_t FIX_CODC[] = {'c', 'o', 'd', 'c', 'm', '?', '?', '?', '?'};

// Four frames of 16-bit little-endian stereo PCM, as a stream's body.
static const uint8_t FIX_PCM_CHUNK[] = {0x00, 0x10, 0x00, 0xf0, 0x00, 0x20, 0x00, 0xe0,
                                        0x00, 0x30, 0x00, 0xd0, 0xff, 0x7f, 0x00, 0x80};
