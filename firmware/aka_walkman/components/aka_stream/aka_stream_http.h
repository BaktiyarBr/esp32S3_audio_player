// The head of an HTTP or ICY reply, and chunked transfer coding. Plain C,
// tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_stream.h"

#define AKA_HTTP_HEAD_MAX 8192 // the whole head, with the empty line
#define AKA_HTTP_TYPE_MAX 64

typedef struct {
    int status;              // 200 for "ICY 200 OK" too
    bool icy;                // an ICY status line, or any icy- header
    bool chunked;
    int64_t content_length;  // -1 if the head does not say
    int64_t range_start;     // of Content-Range; -1 without one
    uint32_t metaint;        // 0: no ICY metadata in the body
    uint16_t bitrate_kbps;   // icy-br
    char content_type[AKA_HTTP_TYPE_MAX]; // lower case, without parameters
    char name[AKA_STREAM_NAME_MAX];       // icy-name
    char location[AKA_STREAM_URL_MAX];
} aka_http_head_t;

// The length of the head at the start of `data`, its empty line included, or 0
// while it is not all there.
size_t aka_http_head_end(const uint8_t *data, size_t len);

// `data` holds `len` bytes of a whole head. false: it is not a reply.
bool aka_http_head_parse(const uint8_t *data, size_t len, aka_http_head_t *head);

// ---------------- chunked ----------------

typedef struct {
    uint8_t state;
    bool failed;   // the coding is broken
    bool done;     // the last chunk has been seen
    uint64_t left; // of the chunk
    unsigned digits;
} aka_chunked_t;

void aka_chunked_reset(aka_chunked_t *chunked);

// Takes the coding out of `len` bytes, in place; returns how many are left.
size_t aka_chunked_decode(aka_chunked_t *chunked, uint8_t *data, size_t len);
