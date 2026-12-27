// Plain C, tested on the host.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // strcasestr, on the host
#endif
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_stream_http.h"

#define LINE_MAX_BYTES 512
#define CHUNK_DIGITS_MAX 12

enum {
    CHUNK_SIZE,      // hex digits
    CHUNK_EXTENSION, // to the end of the size line
    CHUNK_DATA,
    CHUNK_AFTER,     // the line end behind the data
    CHUNK_END,
};

size_t aka_http_head_end(const uint8_t *data, size_t len)
{
    // Some Shoutcast servers end their lines with a bare line feed.
    for (size_t i = 0; i + 1 < len; i++) {
        if (data[i] != '\n') {
            continue;
        }
        if (data[i + 1] == '\n') {
            return i + 2;
        }
        if (i + 2 < len && data[i + 1] == '\r' && data[i + 2] == '\n') {
            return i + 3;
        }
    }
    return 0;
}

static bool parse_status(const char *line, aka_http_head_t *head)
{
    const bool icy = strncmp(line, "ICY ", 4) == 0;
    if (!icy && strncmp(line, "HTTP/", 5) != 0) {
        return false;
    }
    const char *space = strchr(line, ' ');
    head->icy = icy;
    head->status = space != NULL ? atoi(space + 1) : 0;
    return head->status >= 100 && head->status < 600;
}

static void copy_text(char *out, size_t size, const char *value)
{
    size_t len = strlen(value);
    len = len < size - 1 ? len : size - 1;
    memcpy(out, value, len);
    out[len] = '\0';
}

static void content_type(const char *value, aka_http_head_t *head)
{
    copy_text(head->content_type, sizeof(head->content_type), value);
    head->content_type[strcspn(head->content_type, "; \t")] = '\0';
    for (char *at = head->content_type; *at != '\0'; at++) {
        *at = (char)tolower((unsigned char)*at);
    }
}

static int64_t number(const char *text)
{
    char *end = NULL;
    const long long value = strtoll(text, &end, 10);
    return end == text || value < 0 ? -1 : (int64_t)value;
}

static void header(const char *name, const char *value, aka_http_head_t *head)
{
    if (strncasecmp(name, "icy-", 4) == 0) {
        head->icy = true;
    }
    if (strcasecmp(name, "content-type") == 0) {
        content_type(value, head);
    } else if (strcasecmp(name, "content-length") == 0) {
        head->content_length = number(value);
    } else if (strcasecmp(name, "content-range") == 0) {
        head->range_start = strncasecmp(value, "bytes ", 6) == 0 ? number(value + 6) : -1;
    } else if (strcasecmp(name, "transfer-encoding") == 0) {
        head->chunked = strcasestr(value, "chunked") != NULL;
    } else if (strcasecmp(name, "location") == 0) {
        // One that does not fit is no address: half of it would be another.
        if (strlen(value) < sizeof(head->location)) {
            copy_text(head->location, sizeof(head->location), value);
        }
    } else if (strcasecmp(name, "icy-metaint") == 0) {
        const int64_t every = number(value);
        head->metaint = every > 0 && every <= UINT32_MAX ? (uint32_t)every : 0;
    } else if (strcasecmp(name, "icy-br") == 0) {
        const int64_t rate = number(value);
        head->bitrate_kbps = rate > 0 && rate <= UINT16_MAX ? (uint16_t)rate : 0;
    } else if (strcasecmp(name, "icy-name") == 0) {
        copy_text(head->name, sizeof(head->name), value);
    }
}

static void header_line(char *line, aka_http_head_t *head)
{
    char *colon = strchr(line, ':');
    if (colon == NULL) {
        return;
    }
    *colon = '\0';
    char *value = colon + 1;
    while (*value == ' ' || *value == '\t') {
        value++;
    }
    header(line, value, head);
}

bool aka_http_head_parse(const uint8_t *data, size_t len, aka_http_head_t *head)
{
    *head = (aka_http_head_t){.content_length = -1, .range_start = -1};
    char line[LINE_MAX_BYTES];
    bool first = true;
    size_t at = 0;
    while (at < len) {
        const uint8_t *end = memchr(data + at, '\n', len - at);
        const size_t whole = end != NULL ? (size_t)(end - (data + at)) : len - at;
        // A longer line is cut: only its name and start matter.
        size_t kept = whole < sizeof(line) - 1 ? whole : sizeof(line) - 1;
        memcpy(line, data + at, kept);
        while (kept > 0 && (line[kept - 1] == '\r' || line[kept - 1] == ' ')) {
            kept--;
        }
        line[kept] = '\0';
        at += whole + 1;
        if (first) {
            if (!parse_status(line, head)) {
                return false;
            }
            first = false;
        } else if (kept > 0) {
            header_line(line, head);
        }
    }
    return !first;
}

void aka_chunked_reset(aka_chunked_t *chunked)
{
    *chunked = (aka_chunked_t){.state = CHUNK_SIZE};
}

static int hex(uint8_t byte)
{
    if (byte >= '0' && byte <= '9') {
        return byte - '0';
    }
    const int lower = byte | 0x20;
    return lower >= 'a' && lower <= 'f' ? lower - 'a' + 10 : -1;
}

static void size_line_ended(aka_chunked_t *chunked)
{
    if (chunked->digits == 0) {
        chunked->failed = true;
    } else if (chunked->left == 0) {
        chunked->done = true;
        chunked->state = CHUNK_END;
    } else {
        chunked->state = CHUNK_DATA;
    }
}

// One byte of the coding around the data.
static void framing(aka_chunked_t *chunked, uint8_t byte)
{
    if (chunked->state == CHUNK_AFTER) {
        if (byte == '\n') {
            chunked->state = CHUNK_SIZE;
            chunked->digits = 0;
            chunked->left = 0;
        } else if (byte != '\r') {
            chunked->failed = true;
        }
        return;
    }
    if (byte == '\n') {
        size_line_ended(chunked);
        return;
    }
    const int digit = chunked->state == CHUNK_SIZE ? hex(byte) : -1;
    if (digit < 0) {
        chunked->state = CHUNK_EXTENSION;
    } else if (++chunked->digits > CHUNK_DIGITS_MAX) {
        chunked->failed = true;
    } else {
        chunked->left = chunked->left * 16 + (unsigned)digit;
    }
}

size_t aka_chunked_decode(aka_chunked_t *chunked, uint8_t *data, size_t len)
{
    size_t at = 0;
    size_t out = 0;
    while (at < len && !chunked->failed && !chunked->done) {
        if (chunked->state != CHUNK_DATA) {
            framing(chunked, data[at++]);
            continue;
        }
        const size_t there = len - at;
        const size_t take = chunked->left < there ? (size_t)chunked->left : there;
        memmove(data + out, data + at, take);
        at += take;
        out += take;
        chunked->left -= take;
        if (chunked->left == 0) {
            chunked->state = CHUNK_AFTER;
        }
    }
    return out;
}
