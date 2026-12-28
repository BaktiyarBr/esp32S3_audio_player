// Plain C, tested on the host.
#include <string.h>
#include <strings.h>

#include "aka_stream_playlist.h"

#define HLS_MARK "#EXT-X-"

bool aka_playlist_is(const char *content_type, const aka_url_t *url)
{
    static const char *const TYPES[] = {
        "audio/x-mpegurl",       "audio/mpegurl",
        "application/x-mpegurl", "application/mpegurl",
        "audio/x-scpls",         "application/pls+xml",
        "application/pls",       "application/vnd.apple.mpegurl",
    };
    for (size_t i = 0; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) {
        if (strcmp(content_type, TYPES[i]) == 0) {
            return true;
        }
    }
    // Served as plain text or bytes by some: the name tells.
    const bool vague = content_type[0] == '\0' || strncmp(content_type, "text/plain", 10) == 0
                       || strcmp(content_type, "application/octet-stream") == 0;
    return vague
           && (aka_url_has_extension(url, "m3u") || aka_url_has_extension(url, "m3u8")
               || aka_url_has_extension(url, "pls"));
}

// An M3U line that is an address, or the value of a PLS "FileN=" line.
static const char *entry_of(const char *line)
{
    if (strncasecmp(line, "File", 4) == 0) {
        const char *equals = strchr(line, '=');
        return equals != NULL ? equals + 1 : NULL;
    }
    // Other PLS keys, comments and section names are not.
    if (line[0] == '#' || line[0] == '[' || strchr(line, '<') != NULL) {
        return NULL;
    }
    const char *equals = strchr(line, '=');
    const char *scheme = strstr(line, "://");
    return equals != NULL && (scheme == NULL || equals < scheme) ? NULL : line;
}

bool aka_playlist_first(const char *text, const char *base, char *url, size_t size)
{
    if (strstr(text, HLS_MARK) != NULL) {
        return false;
    }
    if (strncmp(text, "\xef\xbb\xbf", 3) == 0) {
        text += 3;
    }
    while (*text != '\0') {
        text += strspn(text, " \t\r\n");
        const size_t len = strcspn(text, "\r\n");
        char line[AKA_STREAM_URL_MAX + 16];
        if (len > 0 && len < sizeof(line)) {
            memcpy(line, text, len);
            size_t end = len;
            while (end > 0 && (line[end - 1] == ' ' || line[end - 1] == '\t')) {
                end--;
            }
            line[end] = '\0';
            const char *entry = entry_of(line);
            if (entry != NULL && aka_url_resolve(base, entry, url, size)) {
                return true;
            }
        }
        text += len;
    }
    return false;
}
