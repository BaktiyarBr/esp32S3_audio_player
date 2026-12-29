// See aka_dlna_gena.h. Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_gena.h"

#define SCHEME "http://"
#define HTTP_PORT 80
#define PORT_MAX 65535

// The first "<url>" of a CALLBACK header, if it is http to `peer` itself.
static bool callback_of(const char *header, const unsigned char peer[4], uint16_t *port,
                        char path[AKA_DLNA_CALLBACK_PATH_MAX])
{
    if (header[0] != '<' || strncasecmp(header + 1, SCHEME, strlen(SCHEME)) != 0) {
        return false;
    }
    const char *authority = header + 1 + strlen(SCHEME);
    const char *end = strchr(authority, '>');
    if (end == NULL) {
        return false;
    }
    const char *slash = memchr(authority, '/', (size_t)(end - authority));
    const char *host_end = slash != NULL ? slash : end;
    const char *colon = memchr(authority, ':', (size_t)(host_end - authority));
    unsigned char ip[4];
    if (!aka_dlna_ipv4(authority, (size_t)((colon != NULL ? colon : host_end) - authority), ip)
        || memcmp(ip, peer, sizeof(ip)) != 0) {
        return false;
    }
    uint32_t number = colon != NULL ? 0 : HTTP_PORT;
    for (const char *at = colon != NULL ? colon + 1 : host_end; at < host_end; at++) {
        if (*at < '0' || *at > '9' || number > PORT_MAX) {
            return false;
        }
        number = number * 10 + (uint32_t)(*at - '0');
    }
    if (number == 0 || number > PORT_MAX) {
        return false;
    }
    const size_t len = slash != NULL ? (size_t)(end - slash) : 0;
    if (len >= AKA_DLNA_CALLBACK_PATH_MAX || memchr(host_end, ' ', (size_t)(end - host_end))) {
        return false;
    }
    memcpy(path, len > 0 ? slash : "/", len > 0 ? len : 1);
    path[len > 0 ? len : 1] = '\0';
    *port = (uint16_t)number;
    return true;
}

// "Second-1800"; anything else is the longest.
static uint32_t timeout_of(const char *header)
{
    if (strncasecmp(header, "Second-", 7) != 0) {
        return AKA_DLNA_SUB_TIMEOUT_S;
    }
    uint32_t seconds = 0;
    const char *at = header + 7;
    for (; *at >= '0' && *at <= '9' && seconds <= AKA_DLNA_SUB_TIMEOUT_S; at++) {
        seconds = seconds * 10 + (uint32_t)(*at - '0');
    }
    if (at == header + 7 || seconds > AKA_DLNA_SUB_TIMEOUT_S) {
        return AKA_DLNA_SUB_TIMEOUT_S;
    }
    return seconds < AKA_DLNA_SUB_TIMEOUT_MIN_S ? AKA_DLNA_SUB_TIMEOUT_MIN_S : seconds;
}

static bool expired(const aka_dlna_sub_t *sub, uint32_t now_ms)
{
    return now_ms - sub->renewed_ms >= sub->timeout_s * 1000u;
}

static void expire(aka_dlna_gena_t *gena, uint32_t now_ms)
{
    for (size_t i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        if (gena->subs[i].used && expired(&gena->subs[i], now_ms)) {
            gena->subs[i] = (aka_dlna_sub_t){0};
        }
    }
}

// The subscription of `sid`, if it is `peer`'s.
static aka_dlna_sub_t *find(aka_dlna_gena_t *gena, aka_dlna_service_t service, const char *sid,
                            const unsigned char peer[4])
{
    for (size_t i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        aka_dlna_sub_t *sub = &gena->subs[i];
        if (sub->used && sub->service == service && strcmp(sub->sid, sid) == 0
            && memcmp(sub->ip, peer, sizeof(sub->ip)) == 0) {
            return sub;
        }
    }
    return NULL;
}

// A place for a new one: that of the same callback, which has started over,
// else a free one.
static aka_dlna_sub_t *place(aka_dlna_gena_t *gena, const aka_dlna_sub_t *wanted)
{
    aka_dlna_sub_t *free_one = NULL;
    for (size_t i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        aka_dlna_sub_t *sub = &gena->subs[i];
        if (!sub->used) {
            free_one = free_one != NULL ? free_one : sub;
        } else if (sub->service == wanted->service && sub->port == wanted->port
                   && memcmp(sub->ip, wanted->ip, sizeof(sub->ip)) == 0
                   && strcmp(sub->path, wanted->path) == 0) {
            return sub;
        }
    }
    return free_one;
}

static int granted(const aka_dlna_sub_t *sub, char *extra, size_t size)
{
    const int len = snprintf(extra, size, "SID: %s\r\nTIMEOUT: Second-%" PRIu32 "\r\n", sub->sid,
                             sub->timeout_s);
    return len > 0 && (size_t)len < size ? 200 : 500;
}

int aka_dlna_gena_subscribe(aka_dlna_gena_t *gena, aka_dlna_service_t service,
                            const aka_dlna_request_t *request, const unsigned char peer[4],
                            uint32_t now_ms, uint32_t random, char *extra, size_t size)
{
    expire(gena, now_ms);
    if (request->sid[0] != '\0') { // a renewal
        if (request->callback[0] != '\0' || request->nt[0] != '\0') {
            return 400;
        }
        aka_dlna_sub_t *sub = find(gena, service, request->sid, peer);
        if (sub == NULL) {
            return 412;
        }
        sub->renewed_ms = now_ms;
        sub->timeout_s = timeout_of(request->timeout);
        return granted(sub, extra, size);
    }
    aka_dlna_sub_t wanted = {.used = true,
                             .due = true,
                             .service = service,
                             .renewed_ms = now_ms,
                             .timeout_s = timeout_of(request->timeout)};
    memcpy(wanted.ip, peer, sizeof(wanted.ip));
    if (strcmp(request->nt, "upnp:event") != 0
        || !callback_of(request->callback, peer, &wanted.port, wanted.path)) {
        return 412;
    }
    aka_dlna_sub_t *sub = place(gena, &wanted);
    if (sub == NULL) {
        return 503;
    }
    gena->serial++;
    snprintf(wanted.sid, sizeof(wanted.sid), "uuid:%08" PRIx32 "-616b-4ad1-8a00-%012" PRIx32,
             random, gena->serial);
    *sub = wanted;
    return granted(sub, extra, size);
}

int aka_dlna_gena_unsubscribe(aka_dlna_gena_t *gena, aka_dlna_service_t service,
                              const aka_dlna_request_t *request, const unsigned char peer[4])
{
    if (request->sid[0] == '\0' || request->callback[0] != '\0' || request->nt[0] != '\0') {
        return request->sid[0] == '\0' ? 412 : 400;
    }
    aka_dlna_sub_t *sub = find(gena, service, request->sid, peer);
    if (sub == NULL) {
        return 412;
    }
    *sub = (aka_dlna_sub_t){0};
    return 200;
}

void aka_dlna_gena_changed(aka_dlna_gena_t *gena, aka_dlna_service_t service)
{
    for (size_t i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        if (gena->subs[i].used && gena->subs[i].service == service) {
            gena->subs[i].due = true;
        }
    }
}

int aka_dlna_gena_next(aka_dlna_gena_t *gena, uint32_t now_ms)
{
    expire(gena, now_ms);
    for (int i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        if (gena->subs[i].used && gena->subs[i].due && !gena->subs[i].busy) {
            return i;
        }
    }
    return -1;
}

size_t aka_dlna_gena_notify(aka_dlna_gena_t *gena, int index, const char *body, size_t body_len,
                            char *out, size_t size)
{
    aka_dlna_sub_t *sub = &gena->subs[index];
    const int head = snprintf(out, size,
                              "NOTIFY %s HTTP/1.1\r\nHOST: %u.%u.%u.%u:%u\r\n"
                              "CONTENT-TYPE: text/xml; charset=\"utf-8\"\r\n"
                              "CONTENT-LENGTH: %zu\r\nNT: upnp:event\r\n"
                              "NTS: upnp:propchange\r\nSID: %s\r\nSEQ: %" PRIu32 "\r\n"
                              "CONNECTION: close\r\n\r\n",
                              sub->path, sub->ip[0], sub->ip[1], sub->ip[2], sub->ip[3],
                              (unsigned)sub->port, body_len, sub->sid, sub->seq);
    if (head <= 0 || (size_t)head + body_len >= size) {
        sub->due = false; // it would not fit next time either
        return 0;
    }
    memcpy(out + head, body, body_len);
    sub->busy = true;
    sub->due = false;
    // The sequence wraps to 1: 0 is the first event's alone.
    sub->seq = sub->seq == UINT32_MAX ? 1 : sub->seq + 1;
    return (size_t)head + body_len;
}

void aka_dlna_gena_done(aka_dlna_gena_t *gena, int index, const char *sid, bool delivered)
{
    aka_dlna_sub_t *sub = &gena->subs[index];
    if (!sub->used || strcmp(sub->sid, sid) != 0) {
        return; // the place is another's by now
    }
    sub->busy = false;
    sub->failures = delivered ? 0 : sub->failures + 1;
    if (sub->failures >= AKA_DLNA_NOTIFY_FAILURES) {
        *sub = (aka_dlna_sub_t){0};
    }
}

size_t aka_dlna_gena_count(const aka_dlna_gena_t *gena)
{
    size_t count = 0;
    for (size_t i = 0; i < AKA_DLNA_SUBS_MAX; i++) {
        count += gena->subs[i].used ? 1 : 0;
    }
    return count;
}
