// What the renderer reads from a control point's metadata (DIDL-Lite), and the
// small text helpers around it. Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_av.h"
#include "aka_dlna_http.h"

#define PROTOCOL_INFO_MAX 256
#define RES_MAX 8 // of the resources of one item, this many are looked at

static const char *const PLAYABLE[] = {
    "audio/flac", "audio/x-flac", "audio/mpeg",      "audio/mp3",  "audio/mp4",
    "audio/x-m4a", "audio/m4a",   "audio/aac",       "audio/aacp", "audio/l16",
    "audio/wav",  "audio/x-wav",  "audio/wave",      "audio/vnd.wave",
    "audio/ogg",  "audio/opus",   "application/ogg", "audio/x-mpeg"};

bool aka_dlna_mime_playable(const char *mime)
{
    const size_t len = strcspn(mime, "; ");
    if (len == 0 || (len == 1 && mime[0] == '*') || strncmp(mime, "application/octet", 17) == 0) {
        return true; // says nothing: the stream will tell
    }
    for (size_t i = 0; i < sizeof(PLAYABLE) / sizeof(PLAYABLE[0]); i++) {
        if (len == strlen(PLAYABLE[i]) && strncasecmp(mime, PLAYABLE[i], len) == 0) {
            return true;
        }
    }
    return false;
}

static bool number(const char **at, unsigned max, unsigned *out)
{
    unsigned value = 0;
    const char *from = *at;
    while (**at >= '0' && **at <= '9' && value <= max) {
        value = value * 10 + (unsigned)(*(*at)++ - '0');
    }
    *out = value;
    return *at > from && value <= max;
}

bool aka_dlna_time_parse(const char *text, uint32_t *ms)
{
    unsigned hours = 0;
    unsigned minutes = 0;
    unsigned seconds = 0;
    const char *at = text;
    if (!number(&at, 999, &hours) || *at++ != ':' || !number(&at, 59, &minutes) || *at++ != ':'
        || !number(&at, 59, &seconds)) {
        return false;
    }
    unsigned fraction = 0;
    if (*at == '.') {
        at++;
        for (unsigned scale = 100; *at >= '0' && *at <= '9'; at++, scale /= 10) {
            fraction += (unsigned)(*at - '0') * scale;
        }
    }
    if (*at != '\0') {
        return false;
    }
    *ms = ((hours * 3600u + minutes * 60u + seconds) * 1000u) + fraction;
    return true;
}

void aka_dlna_log_url(const char *url, char *out, size_t size)
{
    const char *scheme = strstr(url, "://");
    const char *authority = scheme != NULL ? scheme + 3 : url;
    size_t host_len = strcspn(authority, "/?#");
    const char *path = authority + host_len;
    const char *user = memchr(authority, '@', host_len);
    const char *host = authority;
    if (user != NULL) {
        host_len -= (size_t)(user + 1 - authority);
        host = user + 1;
    }
    size_t name_len = 0;
    while (name_len < host_len && host[name_len] != ':') {
        name_len++;
    }
    const bool address =
        (host_len > 0 && host[0] == '[') || aka_dlna_ipv4(host, name_len, NULL);
    snprintf(out, size, "%.*s%.*s", address ? 3 : (int)name_len, address ? "***" : host,
             (int)strcspn(path, "?#"), path);
}

// The third field of "http-get:*:audio/flac:*".
static void mime_of(const char *protocol_info, char *out, size_t size)
{
    const char *at = protocol_info;
    for (int colon = 0; colon < 2 && at != NULL; colon++) {
        at = strchr(at, ':');
        at = at != NULL ? at + 1 : NULL;
    }
    snprintf(out, size, "%.*s", at != NULL ? (int)strcspn(at, ":") : 0, at != NULL ? at : "");
}

static void text_of(aka_xml_span_t doc, const char *name, char *out, size_t size)
{
    aka_xml_span_t inner;
    out[0] = '\0';
    if (aka_xml_find(doc, name, &inner, NULL)) {
        (void)aka_xml_text(inner, out, size); // a long one is cut
    }
}

// The <res> of the address that plays, else the first one: its type and length.
static void resource(aka_dlna_av_t *av, aka_xml_span_t doc)
{
    aka_xml_span_t inner;
    aka_xml_span_t tag;
    for (int i = 0; i < RES_MAX && aka_xml_find(doc, "res", &inner, &tag); i++) {
        const bool ours = aka_xml_text(inner, av->address, sizeof(av->address))
                          && strcmp(av->address, av->uri) == 0;
        if (i == 0 || ours) {
            char info[PROTOCOL_INFO_MAX] = "";
            char duration[32] = "";
            if (aka_xml_attribute(tag, "protocolInfo", info, sizeof(info))) {
                mime_of(info, av->mime, sizeof(av->mime));
            } else {
                av->mime[0] = '\0';
            }
            if (!aka_xml_attribute(tag, "duration", duration, sizeof(duration))
                || !aka_dlna_time_parse(duration, &av->meta_duration_ms)) {
                av->meta_duration_ms = 0;
            }
        }
        if (ours) {
            return;
        }
        const char *end = inner.at + inner.len;
        doc = (aka_xml_span_t){.at = end, .len = (size_t)(doc.at + doc.len - end)};
    }
}

void aka_dlna_av_metadata(aka_dlna_av_t *av, const char *didl)
{
    const aka_xml_span_t doc = {.at = didl, .len = strlen(didl)};
    av->title[0] = '\0';
    av->artist[0] = '\0';
    av->album[0] = '\0';
    av->mime[0] = '\0';
    av->meta_duration_ms = 0;
    if (!aka_xml_safe(doc.at, doc.len)) {
        return;
    }
    text_of(doc, "title", av->title, sizeof(av->title));
    text_of(doc, "artist", av->artist, sizeof(av->artist));
    if (av->artist[0] == '\0') {
        text_of(doc, "creator", av->artist, sizeof(av->artist));
    }
    text_of(doc, "album", av->album, sizeof(av->album));
    resource(av, doc);
}
