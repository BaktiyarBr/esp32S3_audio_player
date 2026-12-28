// See aka_dlna_http.h. Plain C, tested on the host.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_http.h"

// The length of the head, its empty line included, or 0 while it is not there.
static size_t head_end(const char *data, size_t len)
{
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

// Text only: no byte that could end up in a log or a reply as something else.
static bool clean(const char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        const unsigned char c = (unsigned char)data[i];
        if (c < 0x20 && c != '\r' && c != '\n' && c != '\t') {
            return false;
        }
        if (c == 0x7f || (c == '\r' && (i + 1 >= len || data[i + 1] != '\n'))) {
            return false;
        }
    }
    return true;
}

static bool keep(char *out, size_t size, const char *value, size_t len)
{
    if (len >= size) {
        return false;
    }
    memcpy(out, value, len);
    out[len] = '\0';
    return true;
}

static int method_of(const char *text, size_t len, aka_dlna_method_t *method)
{
    static const char *const NAMES[] = {[AKA_DLNA_GET] = "GET",
                                        [AKA_DLNA_HEAD] = "HEAD",
                                        [AKA_DLNA_POST] = "POST",
                                        [AKA_DLNA_SUBSCRIBE] = "SUBSCRIBE",
                                        [AKA_DLNA_UNSUBSCRIBE] = "UNSUBSCRIBE"};
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        if (len == strlen(NAMES[i]) && memcmp(text, NAMES[i], len) == 0) {
            *method = (aka_dlna_method_t)i;
            return 200;
        }
    }
    return 501;
}

static int request_line(const char *line, size_t len, aka_dlna_request_t *out)
{
    const char *space = memchr(line, ' ', len);
    if (space == NULL) {
        return 400;
    }
    const int method = method_of(line, (size_t)(space - line), &out->method);
    if (method != 200) {
        return method;
    }
    const char *path = space + 1;
    const size_t left = len - (size_t)(path - line);
    const char *end = memchr(path, ' ', left);
    if (end == NULL || path[0] != '/') {
        return 400;
    }
    if (!keep(out->path, sizeof(out->path), path, (size_t)(end - path))) {
        return 404; // none of ours is that long
    }
    const size_t rest = left - (size_t)(end + 1 - path);
    return rest == 8 && memcmp(end + 1, "HTTP/1.", 7) == 0 ? 200 : 505;
}

static bool content_length(const char *value, size_t len, size_t *out)
{
    size_t number = 0;
    for (size_t i = 0; i < len; i++) {
        if (value[i] < '0' || value[i] > '9' || number > AKA_DLNA_BODY_MAX) {
            return false;
        }
        number = number * 10 + (size_t)(value[i] - '0');
    }
    *out = number;
    return len > 0;
}

typedef struct {
    bool has_length;
    bool too_long; // a length beyond what is taken
} seen_t;

static bool is(const char *name, size_t len, const char *wanted)
{
    return len == strlen(wanted) && strncasecmp(name, wanted, len) == 0;
}

static int header(const char *line, size_t len, aka_dlna_request_t *out, seen_t *seen)
{
    const char *colon = memchr(line, ':', len);
    if (colon == NULL || colon == line) {
        return 400;
    }
    const size_t name = (size_t)(colon - line);
    const char *value = colon + 1;
    size_t n = len - name - 1;
    while (n > 0 && (*value == ' ' || *value == '\t')) {
        value++;
        n--;
    }
    while (n > 0 && (value[n - 1] == ' ' || value[n - 1] == '\t')) {
        n--;
    }
    const struct {
        const char *name;
        char *out;
        size_t size;
    } KEPT[] = {
        {"host", out->host, sizeof(out->host)},
        {"soapaction", out->soap_action, sizeof(out->soap_action)},
        {"callback", out->callback, sizeof(out->callback)},
        {"nt", out->nt, sizeof(out->nt)},
        {"sid", out->sid, sizeof(out->sid)},
        {"timeout", out->timeout, sizeof(out->timeout)},
    };
    for (size_t i = 0; i < sizeof(KEPT) / sizeof(KEPT[0]); i++) {
        if (is(line, name, KEPT[i].name)) {
            return keep(KEPT[i].out, KEPT[i].size, value, n) ? 200 : 400;
        }
    }
    if (is(line, name, "content-length")) {
        size_t length = 0;
        if (!content_length(value, n, &length) || (seen->has_length && length != out->body_len)) {
            const bool digits = n > 0 && strspn(value, "0123456789") >= n;
            return digits && !seen->has_length ? 413 : 400;
        }
        seen->has_length = true;
        out->body_len = length;
        return length > AKA_DLNA_BODY_MAX ? 413 : 200;
    }
    // A body in chunks is not taken: none of the control points sends one.
    return is(line, name, "transfer-encoding") ? 501 : 200;
}

static int head(const char *data, size_t len, aka_dlna_request_t *out)
{
    if (!clean(data, len)) {
        return 400;
    }
    seen_t seen = {0};
    size_t at = 0;
    bool first = true;
    while (at < len) {
        const char *end = memchr(data + at, '\n', len - at);
        const size_t whole = end != NULL ? (size_t)(end - (data + at)) : len - at;
        const size_t line = whole > 0 && data[at + whole - 1] == '\r' ? whole - 1 : whole;
        if (line > 0) {
            const int status = first ? request_line(data + at, line, out)
                                     : header(data + at, line, out, &seen);
            if (status != 200) {
                return status;
            }
            first = false;
        }
        at += whole + 1;
    }
    if (first) {
        return 400;
    }
    return out->method == AKA_DLNA_POST && !seen.has_length ? 411 : 200;
}

int aka_dlna_request_parse(const char *data, size_t len, aka_dlna_request_t *out)
{
    const size_t end = head_end(data, len);
    if (end == 0) {
        return len >= AKA_DLNA_HEAD_MAX ? 431 : 0;
    }
    if (end > AKA_DLNA_HEAD_MAX) {
        return 431;
    }
    *out = (aka_dlna_request_t){.head_len = end};
    const int status = head(data, end, out);
    if (status != 200) {
        return status;
    }
    return len - end >= out->body_len ? 200 : 0;
}

static const char *reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 412: return "Precondition Failed";
    case 413: return "Content Too Large";
    case 431: return "Request Header Fields Too Large";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    case 505: return "HTTP Version Not Supported";
    default: return "Internal Server Error";
    }
}

size_t aka_dlna_reply_head(char *out, size_t size, int status, const char *content_type,
                           size_t body_len, const char *extra)
{
    const int len = snprintf(out, size,
                             "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                             "Server: FreeRTOS UPnP/1.0 aka_walkman/1.0\r\n"
                             "Connection: close\r\n%s\r\n",
                             status, reason(status), content_type, body_len,
                             extra != NULL ? extra : "");
    return len > 0 && (size_t)len < size ? (size_t)len : 0;
}

bool aka_dlna_ipv4(const char *text, size_t len, unsigned char ip[4])
{
    unsigned parts = 0;
    size_t at = 0;
    unsigned char out[4];
    while (parts < 4) {
        unsigned value = 0;
        size_t digits = 0;
        while (at < len && text[at] >= '0' && text[at] <= '9' && digits < 3) {
            value = value * 10 + (unsigned)(text[at++] - '0');
            digits++;
        }
        if (digits == 0 || value > 255) {
            return false;
        }
        out[parts++] = (unsigned char)value;
        if (parts < 4 && (at >= len || text[at++] != '.')) {
            return false;
        }
    }
    if (at != len) {
        return false;
    }
    if (ip != NULL) {
        memcpy(ip, out, sizeof(out));
    }
    return true;
}
