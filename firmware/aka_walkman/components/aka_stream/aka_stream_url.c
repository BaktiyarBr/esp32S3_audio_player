// Plain C, tested on the host.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_stream_url.h"

#define HTTP "http://"
#define HTTPS "https://"
#define HTTP_PORT 80
#define HTTPS_PORT 443
#define PORT_MAX 65535

// Spaces and control characters would end up in the request line.
static bool clean(const char *text)
{
    for (const unsigned char *at = (const unsigned char *)text; *at != '\0'; at++) {
        if (*at <= ' ' || *at == 0x7f) {
            return false;
        }
    }
    return true;
}

static bool parse_port(const char *text, size_t len, uint16_t *port)
{
    unsigned value = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        value = value * 10 + (unsigned)(text[i] - '0');
        if (value > PORT_MAX) {
            return false;
        }
    }
    *port = (uint16_t)value;
    return value > 0;
}

// "host" or "host:port".
static bool parse_authority(const char *text, size_t len, aka_url_t *url)
{
    if (memchr(text, '@', len) != NULL || memchr(text, '[', len) != NULL) {
        return false;
    }
    const char *colon = memchr(text, ':', len);
    const size_t host_len = colon != NULL ? (size_t)(colon - text) : len;
    if (host_len == 0 || host_len >= sizeof(url->host)) {
        return false;
    }
    memcpy(url->host, text, host_len);
    url->host[host_len] = '\0';
    return colon == NULL || parse_port(colon + 1, len - host_len - 1, &url->port);
}

bool aka_url_parse(const char *text, aka_url_t *out)
{
    if (text == NULL || strlen(text) >= AKA_STREAM_URL_MAX || !clean(text)) {
        return false;
    }
    const bool tls = strncasecmp(text, HTTPS, strlen(HTTPS)) == 0;
    if (!tls && strncasecmp(text, HTTP, strlen(HTTP)) != 0) {
        return false;
    }
    *out = (aka_url_t){.tls = tls, .port = tls ? HTTPS_PORT : HTTP_PORT};
    const char *authority = text + strlen(tls ? HTTPS : HTTP);
    const size_t len = strcspn(authority, "/?#");
    if (!parse_authority(authority, len, out)) {
        return false;
    }
    const char *rest = authority + len;
    const int rest_len = (int)strcspn(rest, "#");
    const int written = snprintf(out->path, sizeof(out->path), "%s%.*s",
                                 rest_len > 0 && rest[0] == '/' ? "" : "/", rest_len, rest);
    return written > 0 && (size_t)written < sizeof(out->path);
}

static bool put(char *out, size_t size, int written)
{
    aka_url_t parsed;
    return written > 0 && (size_t)written < size && aka_url_parse(out, &parsed);
}

bool aka_url_resolve(const char *base, const char *reference, char *out, size_t size)
{
    aka_url_t from;
    if (reference == NULL || reference[0] == '\0' || !aka_url_parse(base, &from)) {
        return false;
    }
    // A scheme: "://" before any path or query, not one inside them.
    const char *scheme_end = strstr(reference, "://");
    if (scheme_end != NULL && scheme_end < reference + strcspn(reference, "/?#")) {
        return put(out, size, snprintf(out, size, "%s", reference));
    }
    const char *scheme = from.tls ? "https" : "http";
    if (reference[0] == '/' && reference[1] == '/') {
        return put(out, size, snprintf(out, size, "%s:%s", scheme, reference));
    }
    if (reference[0] == '/') {
        return put(out, size,
                   snprintf(out, size, "%s://%s:%u%s", scheme, from.host, (unsigned)from.port,
                            reference));
    }
    // Beside the last part of the base path, its query left out.
    from.path[strcspn(from.path, "?")] = '\0';
    char *slash = strrchr(from.path, '/');
    if (slash != NULL) {
        slash[1] = '\0';
    }
    return put(out, size,
               snprintf(out, size, "%s://%s:%u%s%s", scheme, from.host, (unsigned)from.port,
                        from.path, reference));
}

bool aka_url_has_extension(const aka_url_t *url, const char *extension)
{
    const size_t path = strcspn(url->path, "?");
    const size_t len = strlen(extension);
    return path > len && url->path[path - len - 1] == '.'
           && strncasecmp(url->path + path - len, extension, len) == 0;
}
