// Text from outside. Plain C, tested on the host.
#include "lyrion_text.h"

#include <ctype.h>
#include <string.h>

#define PORT_MAX 65535
#define UTF8_MAX 4
#define REPLACEMENT 0xfffd

bool lyrion_text_address(const char *text, uint16_t default_port, char host[LYRION_HOST_MAX],
                         uint16_t *port)
{
    size_t length = 0;
    while (isalnum((unsigned char)text[length]) || text[length] == '.' || text[length] == '-') {
        length++;
    }
    if (length == 0 || length >= LYRION_HOST_MAX) {
        return false;
    }
    uint32_t number = default_port;
    if (text[length] == ':') {
        const char *p = text + length + 1;
        number = 0;
        while (isdigit((unsigned char)*p) && number <= PORT_MAX) {
            number = number * 10 + (uint32_t)(*p++ - '0');
        }
        if (*p != '\0' || number == 0 || number > PORT_MAX) {
            return false;
        }
    } else if (text[length] != '\0') {
        return false;
    }
    memcpy(host, text, length);
    host[length] = '\0';
    *port = (uint16_t)number;
    return true;
}

static const char *skip_space(const char *p)
{
    while (isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

// Past the closing quote of the string that starts after `p`, or its end.
static const char *skip_string(const char *p)
{
    while (*p != '\0' && *p != '"') {
        p += *p == '\\' && p[1] != '\0' ? 2 : 1;
    }
    return *p == '"' ? p + 1 : p;
}

// Where the value of the first member named `key` starts, or NULL.
static const char *value_of(const char *json, const char *key)
{
    const size_t length = strlen(key);
    const char *p = json;
    while ((p = strchr(p, '"')) != NULL) {
        const char *name = p + 1;
        p = skip_string(name);
        const char *after = skip_space(p);
        if (*after == ':' && (size_t)(p - name) == length + 1
            && memcmp(name, key, length) == 0) {
            return skip_space(after + 1);
        }
    }
    return NULL;
}

static int hex4(const char *p)
{
    int value = 0;
    for (int i = 0; i < 4; i++) {
        const int c = (unsigned char)p[i];
        if (!isxdigit(c)) {
            return -1;
        }
        value = value * 16 + (isdigit(c) ? c - '0' : (tolower(c) - 'a' + 10));
    }
    return value;
}

static size_t utf8(uint32_t code, char out[UTF8_MAX])
{
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    const size_t n = code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    static const uint8_t LEAD[] = {0, 0, 0xc0, 0xe0, 0xf0};
    for (size_t i = n - 1; i > 0; i--) {
        out[i] = (char)(0x80 | (code & 0x3f));
        code >>= 6;
    }
    out[0] = (char)(LEAD[n] | code);
    return n;
}

// One character at `*p`, escape or not, as UTF-8 bytes; moves `*p` past it.
static size_t next_char(const char **p, char out[UTF8_MAX])
{
    const char *s = *p;
    if (*s != '\\') {
        size_t n = 1;
        while (n < UTF8_MAX && ((unsigned char)s[n] & 0xc0) == 0x80) {
            n++;
        }
        memcpy(out, s, n);
        if ((unsigned char)*s < 0x20) {
            out[0] = ' ';
        }
        *p = s + n;
        return n;
    }
    if (s[1] == 'u' && hex4(s + 2) >= 0) {
        uint32_t code = (uint32_t)hex4(s + 2);
        s += 6;
        const bool high = code >= 0xd800 && code < 0xdc00;
        if (high && s[0] == '\\' && s[1] == 'u' && hex4(s + 2) >= 0xdc00
            && hex4(s + 2) < 0xe000) {
            code = 0x10000 + ((code - 0xd800) << 10) + (uint32_t)(hex4(s + 2) - 0xdc00);
            s += 6;
        } else if (code >= 0xd800 && code < 0xe000) {
            code = REPLACEMENT;
        }
        *p = s;
        return utf8(code < 0x20 ? ' ' : code, out);
    }
    out[0] = s[1] == '\0' ? ' ' : strchr("bfnrt", s[1]) != NULL ? ' ' : s[1];
    *p = s + (s[1] == '\0' ? 1 : 2);
    return 1;
}

bool lyrion_text_json_string(const char *json, const char *key, char *out, size_t size)
{
    if (size == 0) {
        return false;
    }
    out[0] = '\0';
    const char *p = value_of(json, key);
    if (p == NULL || *p != '"') {
        return false;
    }
    p++;
    size_t used = 0;
    while (*p != '\0' && *p != '"') {
        char bytes[UTF8_MAX];
        const size_t n = next_char(&p, bytes);
        if (used + n >= size) {
            break;
        }
        memcpy(out + used, bytes, n);
        used += n;
    }
    out[used] = '\0';
    return true;
}

bool lyrion_text_json_milli(const char *json, const char *key, uint32_t *out)
{
    const char *p = value_of(json, key);
    if (p == NULL) {
        return false;
    }
    p += *p == '"' ? 1 : 0;
    if (!isdigit((unsigned char)*p)) {
        return false;
    }
    uint64_t value = 0;
    while (isdigit((unsigned char)*p) && value < UINT32_MAX) {
        value = value * 10 + (uint64_t)(*p++ - '0');
    }
    value *= 1000;
    if (*p == '.') {
        p++;
        for (uint32_t scale = 100; scale > 0 && isdigit((unsigned char)*p); scale /= 10) {
            value += (uint64_t)(*p++ - '0') * scale;
        }
    }
    *out = value < UINT32_MAX ? (uint32_t)value : UINT32_MAX;
    return true;
}
