// See aka_dlna_xml.h. Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_dlna_xml.h"

#define ENTITY_MAX 10 // "&#x10FFFF;"
#define UTF8_MAX 4
#define CODE_MAX 0x10FFFF

// Where `what` starts at or after `from`, or `len`.
static size_t find(const char *doc, size_t len, size_t from, const char *what)
{
    const size_t n = strlen(what);
    for (size_t i = from; i + n <= len; i++) {
        if (memcmp(doc + i, what, n) == 0) {
            return i;
        }
    }
    return len;
}

static bool starts(const char *doc, size_t len, size_t at, const char *what)
{
    const size_t n = strlen(what);
    return at + n <= len && memcmp(doc + at, what, n) == 0;
}

bool aka_xml_safe(const char *doc, size_t len)
{
    return find(doc, len, 0, "<!DOCTYPE") == len && find(doc, len, 0, "<!ENTITY") == len;
}

// The end of a comment, CDATA section or processing instruction that starts at
// `at`, or `at` if none does.
static size_t skip_aside(const char *doc, size_t len, size_t at)
{
    static const char *const ASIDES[][2] = {
        {"<!--", "-->"}, {"<![CDATA[", "]]>"}, {"<?", "?>"}};
    for (size_t i = 0; i < sizeof(ASIDES) / sizeof(ASIDES[0]); i++) {
        if (starts(doc, len, at, ASIDES[i][0])) {
            const size_t end = find(doc, len, at + strlen(ASIDES[i][0]), ASIDES[i][1]);
            return end == len ? len : end + strlen(ASIDES[i][1]);
        }
    }
    return at;
}

// The '>' of the tag that starts at `at`, outside quotes; `len` without one.
static size_t tag_end(const char *doc, size_t len, size_t at)
{
    char quote = '\0';
    for (size_t i = at + 1; i < len; i++) {
        if (quote != '\0') {
            quote = doc[i] == quote ? '\0' : quote;
        } else if (doc[i] == '"' || doc[i] == '\'') {
            quote = doc[i];
        } else if (doc[i] == '>') {
            return i;
        }
    }
    return len;
}

static bool ends_name(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n' || byte == '/'
           || byte == '>';
}

// Whether the tag whose name starts at `at` is called `name`, prefix aside.
static bool named(const char *doc, size_t len, size_t at, const char *name)
{
    size_t end = at;
    size_t local = at;
    while (end < len && !ends_name(doc[end])) {
        if (doc[end] == ':') {
            local = end + 1;
        }
        end++;
    }
    return end - local == strlen(name) && memcmp(doc + local, name, end - local) == 0;
}

// Where the end tag that closes an element called `name` starts, from `at` on.
static size_t closing(const char *doc, size_t len, size_t at, const char *name)
{
    unsigned depth = 0;
    while (at < len) {
        if (doc[at] != '<') {
            at++;
            continue;
        }
        const size_t past = skip_aside(doc, len, at);
        if (past != at) {
            at = past;
            continue;
        }
        const size_t end = tag_end(doc, len, at);
        if (end == len) {
            break;
        }
        if (at + 1 < len && doc[at + 1] == '/') {
            if (named(doc, end, at + 2, name)) {
                if (depth == 0) {
                    return at;
                }
                depth--;
            }
        } else if (named(doc, end, at + 1, name) && doc[end - 1] != '/') {
            depth++;
        }
        at = end + 1;
    }
    return len;
}

bool aka_xml_find(aka_xml_span_t doc, const char *name, aka_xml_span_t *inner,
                  aka_xml_span_t *tag)
{
    size_t at = 0;
    while (doc.at != NULL && at < doc.len) {
        if (doc.at[at] != '<') {
            at++;
            continue;
        }
        const size_t past = skip_aside(doc.at, doc.len, at);
        if (past != at) {
            at = past;
            continue;
        }
        const size_t end = tag_end(doc.at, doc.len, at);
        if (end == doc.len) {
            return false;
        }
        if (at + 1 < doc.len && doc.at[at + 1] != '/' && named(doc.at, end, at + 1, name)) {
            const bool empty = doc.at[end - 1] == '/';
            const size_t stop = empty ? end + 1 : closing(doc.at, doc.len, end + 1, name);
            if (!empty && stop == doc.len) {
                return false;
            }
            *inner = (aka_xml_span_t){.at = doc.at + end + 1,
                                      .len = empty ? 0 : stop - end - 1};
            if (tag != NULL) {
                *tag = (aka_xml_span_t){.at = doc.at + at + 1,
                                        .len = end - at - 1 - (empty ? 1 : 0)};
            }
            return true;
        }
        at = end + 1;
    }
    return false;
}

static size_t utf8(unsigned long code, char out[UTF8_MAX])
{
    if (code < 0x80) {
        out[0] = (char)code;
        return 1;
    }
    if (code < 0x800) {
        out[0] = (char)(0xC0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3F));
        return 2;
    }
    if (code < 0x10000) {
        out[0] = (char)(0xE0 | (code >> 12));
        out[1] = (char)(0x80 | ((code >> 6) & 0x3F));
        out[2] = (char)(0x80 | (code & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (code >> 18));
    out[1] = (char)(0x80 | ((code >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((code >> 6) & 0x3F));
    out[3] = (char)(0x80 | (code & 0x3F));
    return 4;
}

// The reference at the start of `at`: its length, and in `out` what it stands
// for. 0: it is none that is known.
static size_t reference(const char *at, size_t len, char out[UTF8_MAX], size_t *bytes)
{
    static const struct {
        const char *text;
        char byte;
    } NAMED[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
    for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); i++) {
        if (starts(at, len, 0, NAMED[i].text)) {
            out[0] = NAMED[i].byte;
            *bytes = 1;
            return strlen(NAMED[i].text);
        }
    }
    if (!starts(at, len, 0, "&#")) {
        return 0;
    }
    const bool hex = len > 2 && at[2] == 'x';
    unsigned long code = 0;
    size_t i = hex ? 3 : 2;
    const size_t first = i;
    for (; i < len && i < ENTITY_MAX && at[i] != ';'; i++) {
        const char c = at[i];
        const int digit = c >= '0' && c <= '9'          ? c - '0'
                          : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10
                          : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                        : -1;
        if (digit < 0) {
            return 0;
        }
        code = code * (hex ? 16 : 10) + (unsigned)digit;
    }
    if (i == first || i >= len || at[i] != ';' || code > CODE_MAX) {
        return 0;
    }
    *bytes = code == 0 ? 0 : utf8(code, out);
    return i + 1;
}

typedef struct {
    char *out;
    size_t size;
    size_t len;
    bool full;
} sink_t;

static void put(sink_t *sink, const char *bytes, size_t n)
{
    if (sink->full || n == 0) {
        return;
    }
    if (sink->len + n >= sink->size) {
        sink->full = true;
        // Not half of a character: its first byte goes with it.
        if (((unsigned char)bytes[0] & 0xC0) == 0x80) {
            while (sink->len > 0 && ((unsigned char)sink->out[sink->len - 1] & 0xC0) == 0x80) {
                sink->len--;
            }
            sink->len -= sink->len > 0 ? 1 : 0;
        }
        return;
    }
    memcpy(sink->out + sink->len, bytes, n);
    sink->len += n;
}

bool aka_xml_text(aka_xml_span_t raw, char *out, size_t size)
{
    if (out == NULL || size == 0) {
        return false;
    }
    sink_t sink = {.out = out, .size = size};
    size_t at = 0;
    while (at < raw.len) {
        if (starts(raw.at, raw.len, at, "<![CDATA[")) {
            const size_t from = at + strlen("<![CDATA[");
            const size_t end = find(raw.at, raw.len, from, "]]>");
            for (size_t i = from; i < end; i++) {
                put(&sink, raw.at + i, 1);
            }
            at = end + strlen("]]>");
            continue;
        }
        char bytes[UTF8_MAX];
        size_t n = 0;
        const size_t used =
            raw.at[at] == '&' ? reference(raw.at + at, raw.len - at, bytes, &n) : 0;
        if (used > 0) {
            put(&sink, bytes, n);
            at += used;
        } else {
            put(&sink, raw.at + at, raw.at[at] == '\0' ? 0 : 1);
            at++;
        }
    }
    out[sink.len] = '\0';
    return !sink.full;
}

bool aka_xml_attribute(aka_xml_span_t tag, const char *name, char *out, size_t size)
{
    const size_t n = strlen(name);
    size_t at = 0;
    while (at < tag.len) {
        const char c = tag.at[at];
        if (c == '"' || c == '\'') { // a value: nothing in it is a name
            at++;
            while (at < tag.len && tag.at[at] != c) {
                at++;
            }
            at++;
            continue;
        }
        const bool begins = at > 0 && ends_name(tag.at[at - 1]);
        if (begins && at + n + 1 < tag.len && memcmp(tag.at + at, name, n) == 0
            && tag.at[at + n] == '=') {
            const char quote = tag.at[at + n + 1];
            const size_t from = at + n + 2;
            size_t end = from;
            while (end < tag.len && tag.at[end] != quote) {
                end++;
            }
            if ((quote != '"' && quote != '\'') || end >= tag.len) {
                return false;
            }
            const aka_xml_span_t value = {.at = tag.at + from, .len = end - from};
            return aka_xml_text(value, out, size);
        }
        at++;
    }
    return false;
}

bool aka_xml_append(char *out, size_t size, const char *text)
{
    const size_t len = strlen(out);
    const size_t n = strlen(text);
    if (len + n >= size) {
        return false;
    }
    memcpy(out + len, text, n + 1);
    return true;
}

bool aka_xml_append_escaped(char *out, size_t size, const char *text)
{
    const size_t start = strlen(out);
    size_t len = start;
    for (const char *at = text; *at != '\0'; at++) {
        const unsigned char c = (unsigned char)*at;
        const char one[2] = {*at, '\0'};
        const char *part = *at == '&'    ? "&amp;"
                           : *at == '<'  ? "&lt;"
                           : *at == '>'  ? "&gt;"
                           : *at == '"'  ? "&quot;"
                           : *at == '\'' ? "&apos;"
                           : c < 0x20    ? ""
                                         : one;
        const size_t n = strlen(part);
        if (len + n >= size) {
            out[start] = '\0';
            return false;
        }
        memcpy(out + len, part, n);
        len += n;
    }
    out[len] = '\0';
    return true;
}
