// See aka_dlna_ssdp.h. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_ssdp.h"

#define SERVER "FreeRTOS UPnP/1.0 aka_walkman/1.0"
#define SEARCH_LINE "M-SEARCH * HTTP/1.1"
#define VALUE_MAX 128
#define ALL_TARGETS ((1u << AKA_DLNA_SSDP_TARGETS) - 1)
#define TARGET_UDN 1

static const char *type_of(unsigned target, const char *udn)
{
    static const char *const TYPES[AKA_DLNA_SSDP_TARGETS] = {
        "upnp:rootdevice",
        NULL, // the UUID itself
        "urn:schemas-upnp-org:device:MediaRenderer:1",
        "urn:schemas-upnp-org:service:AVTransport:1",
        "urn:schemas-upnp-org:service:RenderingControl:1",
        "urn:schemas-upnp-org:service:ConnectionManager:1",
    };
    return target == TARGET_UDN ? udn : TYPES[target];
}

// The value of header `name` in a datagram, as a string. false: none, or too
// long to be one of ours.
static bool header(const char *data, size_t len, const char *name, char out[VALUE_MAX])
{
    const size_t n = strlen(name);
    size_t at = 0;
    while (at < len) {
        const char *end = memchr(data + at, '\n', len - at);
        const size_t whole = end != NULL ? (size_t)(end - (data + at)) : len - at;
        const char *line = data + at;
        at += whole + 1;
        if (whole <= n || strncasecmp(line, name, n) != 0 || line[n] != ':') {
            continue;
        }
        const char *value = line + n + 1;
        size_t kept = whole - n - 1;
        while (kept > 0 && (*value == ' ' || *value == '\t')) {
            value++;
            kept--;
        }
        while (kept > 0 && (value[kept - 1] == '\r' || value[kept - 1] == ' ')) {
            kept--;
        }
        if (kept >= VALUE_MAX) {
            return false;
        }
        memcpy(out, value, kept);
        out[kept] = '\0';
        return true;
    }
    return false;
}

unsigned aka_dlna_ssdp_search(const char *data, size_t len, const char *udn, unsigned *mx_s)
{
    if (len <= strlen(SEARCH_LINE) || memcmp(data, SEARCH_LINE, strlen(SEARCH_LINE)) != 0) {
        return 0;
    }
    char value[VALUE_MAX];
    if (!header(data, len, "MAN", value) || strcmp(value, "\"ssdp:discover\"") != 0) {
        return 0;
    }
    unsigned mx = 0;
    if (header(data, len, "MX", value)) {
        for (const char *at = value; *at >= '0' && *at <= '9' && mx <= AKA_DLNA_SSDP_MX_MAX;
             at++) {
            mx = mx * 10 + (unsigned)(*at - '0');
        }
    }
    *mx_s = mx > AKA_DLNA_SSDP_MX_MAX ? AKA_DLNA_SSDP_MX_MAX : mx;
    if (!header(data, len, "ST", value)) {
        return 0;
    }
    if (strcmp(value, "ssdp:all") == 0) {
        return ALL_TARGETS;
    }
    for (unsigned target = 0; target < AKA_DLNA_SSDP_TARGETS; target++) {
        if (strcmp(value, type_of(target, udn)) == 0) {
            return 1u << target;
        }
    }
    return 0;
}

// "uuid:x" for the UUID itself, else "uuid:x::<type>".
static void usn_of(unsigned target, const char *udn, char *out, size_t size)
{
    const bool plain = target == TARGET_UDN;
    snprintf(out, size, "%s%s%s", udn, plain ? "" : "::", plain ? "" : type_of(target, udn));
}

static size_t written(int len, size_t size)
{
    return len > 0 && (size_t)len < size ? (size_t)len : 0;
}

size_t aka_dlna_ssdp_reply(char *out, size_t size, unsigned target, const char *udn,
                           const char *location)
{
    if (target >= AKA_DLNA_SSDP_TARGETS) {
        return 0;
    }
    char usn[VALUE_MAX];
    usn_of(target, udn, usn, sizeof(usn));
    return written(snprintf(out, size,
                            "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=%d\r\nEXT:\r\n"
                            "LOCATION: %s\r\nSERVER: " SERVER "\r\nST: %s\r\nUSN: %s\r\n"
                            "CONTENT-LENGTH: 0\r\n\r\n",
                            AKA_DLNA_SSDP_MAX_AGE_S, location, type_of(target, udn), usn),
                   size);
}

size_t aka_dlna_ssdp_notify(char *out, size_t size, unsigned target, const char *udn,
                            const char *location, bool alive)
{
    if (target >= AKA_DLNA_SSDP_TARGETS) {
        return 0;
    }
    char usn[VALUE_MAX];
    usn_of(target, udn, usn, sizeof(usn));
    if (!alive) {
        return written(snprintf(out, size,
                                "NOTIFY * HTTP/1.1\r\nHOST: %s:%d\r\nNT: %s\r\n"
                                "NTS: ssdp:byebye\r\nUSN: %s\r\n\r\n",
                                AKA_DLNA_SSDP_GROUP, AKA_DLNA_SSDP_PORT, type_of(target, udn),
                                usn),
                       size);
    }
    return written(snprintf(out, size,
                            "NOTIFY * HTTP/1.1\r\nHOST: %s:%d\r\nCACHE-CONTROL: max-age=%d\r\n"
                            "LOCATION: %s\r\nNT: %s\r\nNTS: ssdp:alive\r\nSERVER: " SERVER
                            "\r\nUSN: %s\r\n\r\n",
                            AKA_DLNA_SSDP_GROUP, AKA_DLNA_SSDP_PORT, AKA_DLNA_SSDP_MAX_AGE_S,
                            location, type_of(target, udn), usn),
                   size);
}
