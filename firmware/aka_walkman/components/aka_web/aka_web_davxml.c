#include "aka_web_davxml.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define HREF_BYTES (3 * AKA_WEB_PATH_MAX)
#define NAME_BYTES (6 * AKA_WEB_NAME_MAX + 1)
#define SCHEME "http://"
#define PREFIX "/dav"

bool aka_web_xml_escape(const char *text, char *out, size_t size)
{
    size_t used = 0;
    for (; *text != '\0'; text++) {
        const char *piece = *text == '&'    ? "&amp;"
                            : *text == '<'  ? "&lt;"
                            : *text == '>'  ? "&gt;"
                            : *text == '"'  ? "&quot;"
                            : *text == '\'' ? "&apos;"
                                            : NULL;
        const size_t len = piece != NULL ? strlen(piece) : 1;
        if (used + len >= size) {
            return false;
        }
        memcpy(out + used, piece != NULL ? piece : text, len);
        used += len;
    }
    if (size == 0) {
        return false;
    }
    out[used] = '\0';
    return true;
}

bool aka_web_dav_response(const aka_web_dav_item_t *item, char *out, size_t size)
{
    // The server task is the only caller, and its stack is short.
    static char href[HREF_BYTES];
    static char name[NAME_BYTES];
    const char *rel = aka_web_path_rel(item->path);
    const bool root = aka_web_path_is_root(item->path);
    const char *last = strrchr(rel, '/');
    if (!aka_web_url_encode(rel, href, sizeof(href))
        || !aka_web_xml_escape(last != NULL && !root ? last + 1 : "", name, sizeof(name))) {
        return false;
    }
    char date[AKA_WEB_DATE_BYTES] = "";
    struct tm utc;
    if (gmtime_r(&item->modified, &utc) != NULL) {
        strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S GMT", &utc);
    }
    char kind[128];
    if (item->folder) {
        snprintf(kind, sizeof(kind), "<D:resourcetype><D:collection/></D:resourcetype>");
    } else {
        snprintf(kind, sizeof(kind),
                 "<D:resourcetype/><D:getcontentlength>%" PRIu32 "</D:getcontentlength>",
                 item->bytes);
    }
    char room[160] = "";
    if (item->quota) {
        snprintf(room, sizeof(room),
                 "<D:quota-available-bytes>%" PRIu64 "</D:quota-available-bytes>"
                 "<D:quota-used-bytes>%" PRIu64 "</D:quota-used-bytes>",
                 item->unused, item->used);
    }
    const int len =
        snprintf(out, size,
                 "<D:response><D:href>" PREFIX "%s%s</D:href><D:propstat><D:prop>"
                 "<D:displayname>%s</D:displayname>%s<D:getlastmodified>%s</D:getlastmodified>%s"
                 "</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>",
                 href, item->folder && !root ? "/" : "", name, kind, date, room);
    return len > 0 && (size_t)len < size;
}

// "name:80" is "name".
static size_t without_port_80(const char *authority, size_t len)
{
    return len > 3 && strncmp(authority + len - 3, ":80", 3) == 0 ? len - 3 : len;
}

bool aka_web_dav_destination(const char *header, const char *host, char path[AKA_WEB_PATH_MAX],
                             aka_web_path_t *made)
{
    static char decoded[AKA_WEB_PATH_MAX];
    if (strncasecmp(header, SCHEME, strlen(SCHEME)) == 0) {
        header += strlen(SCHEME);
        const size_t len = strcspn(header, "/");
        const size_t named = without_port_80(header, len);
        if (without_port_80(host, strlen(host)) != named || strncasecmp(header, host, named) != 0) {
            return false;
        }
        header += len;
    }
    const size_t prefix = strlen(PREFIX);
    if (strncmp(header, PREFIX, prefix) != 0 || (header[prefix] != '/' && header[prefix] != '\0')) {
        return false;
    }
    header += prefix;
    if (!aka_web_url_decode(header, strcspn(header, "?#"), decoded, sizeof(decoded))) {
        return false;
    }
    *made = aka_web_path_make(decoded, path, AKA_WEB_PATH_MAX);
    return true;
}
