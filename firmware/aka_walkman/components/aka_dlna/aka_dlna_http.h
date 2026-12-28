// The requests that control points send, and the replies. Anyone on the network
// can send one, so every field has a fixed room and what does not fit is
// refused, never cut. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_DLNA_HEAD_MAX 4096  // request line and headers
#define AKA_DLNA_BODY_MAX 16384 // a SOAP request with its metadata

typedef enum {
    AKA_DLNA_GET,
    AKA_DLNA_HEAD,
    AKA_DLNA_POST,
    AKA_DLNA_SUBSCRIBE,
    AKA_DLNA_UNSUBSCRIBE,
} aka_dlna_method_t;

typedef struct {
    aka_dlna_method_t method;
    char path[64];
    char host[64];
    char soap_action[160];
    char callback[256];
    char nt[32];
    char sid[64];
    char timeout[32];
    size_t head_len; // with the empty line
    size_t body_len; // Content-Length
} aka_dlna_request_t;

// `data` holds what has arrived. 0: more is needed (the head is not all there,
// or the body is not). 200: the request is whole, `out` filled. Else the status
// to refuse it with, after which the connection is closed.
int aka_dlna_request_parse(const char *data, size_t len, aka_dlna_request_t *out);

// The head of a reply, which closes the connection. `extra` (NULL allowed) is
// whole header lines, each with its CRLF. Returns its length, 0 if it did not
// fit.
size_t aka_dlna_reply_head(char *out, size_t size, int status, const char *content_type,
                           size_t body_len, const char *extra);

// Whether `text` is an IPv4 address in dotted form; `ip` (NULL allowed) gets it
// in network byte order.
bool aka_dlna_ipv4(const char *text, size_t len, unsigned char ip[4]);
