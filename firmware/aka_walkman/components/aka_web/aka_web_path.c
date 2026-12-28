#include "aka_web_path.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define OWN_FOLDER ".aka"
#define OWN_FOLDER_ALIAS "aka~" // its short name on FAT: AKA~1

static int hex(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

bool aka_web_url_decode(const char *in, size_t len, char *out, size_t size)
{
    size_t used = 0;
    for (size_t i = 0; i < len; i++) {
        char c = in[i];
        if (c == '%') {
            const int high = i + 2 < len ? hex(in[i + 1]) : -1;
            const int low = i + 2 < len ? hex(in[i + 2]) : -1;
            if (high < 0 || low < 0 || (high == 0 && low == 0)) {
                return false;
            }
            c = (char)(high * 16 + low);
            i += 2;
        }
        if (used + 1 >= size) {
            return false;
        }
        out[used++] = c;
    }
    if (size == 0) {
        return false;
    }
    out[used] = '\0';
    return true;
}

static bool unreserved(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'
           || c == '.' || c == '_' || c == '~' || c == '/';
}

bool aka_web_url_encode(const char *in, char *out, size_t size)
{
    size_t used = 0;
    for (; *in != '\0'; in++) {
        const unsigned char c = (unsigned char)*in;
        const size_t need = unreserved(c) ? 1 : 3;
        if (used + need >= size) {
            return false;
        }
        if (need == 1) {
            out[used] = (char)c;
        } else {
            snprintf(out + used, need + 1, "%%%02X", c);
        }
        used += need;
    }
    if (size == 0) {
        return false;
    }
    out[used] = '\0';
    return true;
}

// Continuation bytes of the sequence that `lead` starts, and its lowest code.
static int sequence(uint8_t lead, uint32_t *code, uint32_t *lowest)
{
    if (lead < 0x80) {
        *code = lead;
        *lowest = 0;
        return 0;
    }
    if ((lead & 0xe0) == 0xc0) {
        *code = lead & 0x1f;
        *lowest = 0x80;
        return 1;
    }
    if ((lead & 0xf0) == 0xe0) {
        *code = lead & 0x0f;
        *lowest = 0x800;
        return 2;
    }
    if ((lead & 0xf8) == 0xf0) {
        *code = lead & 0x07;
        *lowest = 0x10000;
        return 3;
    }
    return -1;
}

bool aka_web_utf8_valid(const char *text)
{
    const uint8_t *at = (const uint8_t *)text;
    while (*at != '\0') {
        uint32_t code = 0;
        uint32_t lowest = 0;
        const int more = sequence(*at++, &code, &lowest);
        if (more < 0) {
            return false;
        }
        for (int i = 0; i < more; i++, at++) {
            if ((*at & 0xc0) != 0x80) {
                return false;
            }
            code = code << 6 | (*at & 0x3f);
        }
        if (code < lowest || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

// One name between slashes. FAT drops dots and spaces at the end of a name, so
// "a." would be "a" and "..." could be taken for something else: refused.
static bool name_sound(const char *name, size_t len)
{
    if (len > AKA_WEB_NAME_MAX || name[len - 1] == '.' || name[len - 1] == ' ') {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        const unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7f || strchr("\"*:<>?|\\", c) != NULL) {
            return false;
        }
    }
    return true;
}

static bool own_folder(const char *name, size_t len)
{
    if (len == strlen(OWN_FOLDER) && strncasecmp(name, OWN_FOLDER, len) == 0) {
        return true;
    }
    return len > strlen(OWN_FOLDER_ALIAS)
           && strncasecmp(name, OWN_FOLDER_ALIAS, strlen(OWN_FOLDER_ALIAS)) == 0;
}

static aka_web_path_t refuse(char *out, aka_web_path_t why)
{
    out[0] = '\0';
    return why;
}

aka_web_path_t aka_web_path_make(const char *rel, char *out, size_t size)
{
    if (size == 0) {
        return AKA_WEB_PATH_BAD;
    }
    if (size <= strlen(AKA_WEB_ROOT) || !aka_web_utf8_valid(rel)) {
        return refuse(out, AKA_WEB_PATH_BAD);
    }
    size_t used = strlen(AKA_WEB_ROOT);
    memcpy(out, AKA_WEB_ROOT, used + 1);
    for (bool first = true; *rel != '\0';) {
        if (*rel == '/') {
            rel++;
            continue;
        }
        const size_t len = strcspn(rel, "/");
        if (!name_sound(rel, len)) {
            return refuse(out, AKA_WEB_PATH_BAD);
        }
        if (first && own_folder(rel, len)) {
            return refuse(out, AKA_WEB_PATH_FORBIDDEN);
        }
        if (used + 1 + len >= size) {
            return refuse(out, AKA_WEB_PATH_BAD);
        }
        out[used++] = '/';
        memcpy(out + used, rel, len);
        used += len;
        out[used] = '\0';
        rel += len;
        first = false;
    }
    return AKA_WEB_PATH_OK;
}

bool aka_web_path_is_root(const char *full)
{
    return strcmp(full, AKA_WEB_ROOT) == 0;
}

const char *aka_web_path_rel(const char *full)
{
    const char *rel = full + strlen(AKA_WEB_ROOT);
    return rel[0] == '\0' ? "/" : rel;
}

bool aka_web_path_within(const char *path, const char *dir)
{
    const size_t len = strlen(dir);
    return strncasecmp(path, dir, len) == 0 && (path[len] == '\0' || path[len] == '/');
}
