// Finds the frames of an MP3 byte stream, one after the other, skipping whatever
// lies between them. Plain C, tested on the host.
#pragma once

#include "aka_mp3_frame.h"
#include "aka_src.h"
#include "esp_err.h"

// Holds enough frames to tell a real first frame from bytes that look like one.
#define AKA_MP3_WINDOW_BYTES (16 * 1024)

typedef struct {
    aka_src_t *src;
    uint64_t audio_start; // offset of the first byte after the ID3v2 tags
    size_t pos;           // of the next unread byte in window[]
    size_t len;           // bytes in window[]
    bool ended;           // the source has no more bytes
    bool synced;          // window[pos] follows a frame
    bool locked;          // `first` is set: only its kind of frame is taken
    uint8_t first[AKA_MP3_HEADER_BYTES];
    uint8_t window[AKA_MP3_WINDOW_BYTES];
} aka_mp3_stream_t;

// Starts at the source's position, which is the start of the file, and skips
// any ID3v2 tags. ESP_ERR_INVALID_SIZE if the stream ends inside one.
esp_err_t aka_mp3_stream_open(aka_mp3_stream_t *stream, aka_src_t *src);

// The next whole frame. *frame stays valid until the next call. After a failed
// search, *frame is NULL and the result says why:
//   ESP_OK                the stream is over
//   ESP_ERR_INVALID_SIZE  the stream ends inside a frame
//   ESP_ERR_NOT_FOUND     no frame within `skip_limit` bytes
//   ESP_FAIL              read error
esp_err_t aka_mp3_stream_next(aka_mp3_stream_t *stream, size_t skip_limit, const uint8_t **frame,
                              aka_mp3_header_t *header);

// Back to the first frame. ESP_ERR_NOT_SUPPORTED if the source cannot go back.
esp_err_t aka_mp3_stream_rewind(aka_mp3_stream_t *stream);
