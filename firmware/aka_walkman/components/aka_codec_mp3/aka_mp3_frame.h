// The parts of an MP3 stream that are read without decoding any sound: the
// frame header, the ID3v2 tag and the Xing/LAME tag. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_MP3_HEADER_BYTES 4
#define AKA_MP3_ID3V2_HEADER_BYTES 10
// The largest Layer III frame: 320 kbit/s at 32 kHz (or 160 at 8 kHz), padded.
#define AKA_MP3_FRAME_BYTES_MAX 1441

typedef struct {
    uint32_t sample_rate;
    uint16_t frame_bytes; // with the header and the padding byte
    uint16_t samples;     // per channel: 1152 (MPEG-1) or 576
    uint8_t channels;     // as coded: 1 or 2
} aka_mp3_header_t;

// Parses a Layer III frame header. Free format (no bit rate) is not supported.
bool aka_mp3_parse_header(const uint8_t bytes[AKA_MP3_HEADER_BYTES], aka_mp3_header_t *header);

// Whether two headers can belong to one stream: same MPEG version, layer and
// sample rate.
bool aka_mp3_same_stream(const uint8_t *first, const uint8_t *second);

// Whether `head` starts like an ID3v2 tag or a Layer III frame.
bool aka_mp3_probe(const uint8_t *head, size_t len);

// The size of the whole ID3v2 tag that starts at `bytes`, header and footer
// included, or 0 if none starts there.
uint32_t aka_mp3_id3v2_bytes(const uint8_t bytes[AKA_MP3_ID3V2_HEADER_BYTES]);

typedef struct {
    uint32_t frames;  // audio frames after the tag's own; 0 if not given
    uint32_t delay;   // encoder delay in samples; 0 without a LAME tag
    uint32_t padding; // encoder padding in samples; 0 without a LAME tag
} aka_mp3_xing_t;

// Reads the Xing or Info tag that may fill the first frame of a stream. False if
// `frame` (a whole frame) holds sound instead.
bool aka_mp3_parse_xing(const uint8_t *frame, size_t len, aka_mp3_xing_t *xing);
