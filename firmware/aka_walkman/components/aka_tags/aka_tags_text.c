// ID3 and Vorbis text to UTF-8. Plain C, tested on the host.
#include <stdbool.h>
#include <string.h>

#include "aka_tags_priv.h"

#define REPLACEMENT 0xfffdu

typedef struct {
    char *out;
    size_t used;
    bool full;
} writer_t;

static size_t utf8_length(uint32_t code)
{
    return code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
}

// Appends one character; after the first that does not fit, nothing more.
static void put(writer_t *w, uint32_t code)
{
    if (code < 0x20 || (code >= 0x7f && code < 0xa0)) {
        code = ' '; // a line break would end the console line
    }
    const size_t length = utf8_length(code);
    if (w->full || w->used + length >= AKA_TAGS_TEXT_BYTES) {
        w->full = true;
        return;
    }
    static const uint8_t lead[] = {0, 0x00, 0xc0, 0xe0, 0xf0};
    for (size_t i = length - 1; i > 0; i--) {
        w->out[w->used + i] = (char)(0x80 | (code & 0x3f));
        code >>= 6;
    }
    w->out[w->used] = (char)(lead[length] | code);
    w->used += length;
}

static void from_latin1(writer_t *w, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len && data[i] != 0; i++) {
        put(w, data[i]);
    }
}

// The bytes of the sequence that starts with `lead`, 0 if none can.
static size_t sequence_length(uint8_t lead)
{
    if (lead < 0x80) {
        return 1;
    }
    if (lead >= 0xc2 && lead <= 0xdf) {
        return 2;
    }
    if (lead >= 0xe0 && lead <= 0xef) {
        return 3;
    }
    return lead >= 0xf0 && lead <= 0xf4 ? 4 : 0;
}

// Decodes the character at data[0]; returns how many bytes it took.
static size_t next_utf8(const uint8_t *data, size_t len, uint32_t *code)
{
    static const uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
    const size_t length = sequence_length(data[0]);
    *code = REPLACEMENT;
    if (length == 0 || length > len) {
        return 1;
    }
    uint32_t value = length == 1 ? data[0] : data[0] & (0x7fu >> length);
    for (size_t i = 1; i < length; i++) {
        if ((data[i] & 0xc0) != 0x80) {
            return 1;
        }
        value = value << 6 | (data[i] & 0x3f);
    }
    const bool surrogate = value >= 0xd800 && value <= 0xdfff;
    if (value < smallest[length] || value > 0x10ffff || surrogate) {
        return 1;
    }
    *code = value;
    return length;
}

static void from_utf8(writer_t *w, const uint8_t *data, size_t len)
{
    if (len >= 3 && memcmp(data, "\xef\xbb\xbf", 3) == 0) {
        data += 3;
        len -= 3;
    }
    for (size_t i = 0; i < len && data[i] != 0;) {
        uint32_t code = 0;
        i += next_utf8(data + i, len - i, &code);
        put(w, code);
    }
}

static uint32_t unit(const uint8_t *p, bool big_endian)
{
    return big_endian ? (uint32_t)p[0] << 8 | p[1] : (uint32_t)p[1] << 8 | p[0];
}

static void from_utf16(writer_t *w, const uint8_t *data, size_t len, bool big_endian)
{
    for (size_t i = 0; i + 1 < len; i += 2) {
        uint32_t code = unit(data + i, big_endian);
        if (code == 0) {
            return;
        }
        if (code >= 0xd800 && code <= 0xdbff && i + 3 < len) {
            const uint32_t low = unit(data + i + 2, big_endian);
            if (low >= 0xdc00 && low <= 0xdfff) {
                code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
                i += 2;
            }
        }
        put(w, code >= 0xd800 && code <= 0xdfff ? REPLACEMENT : code);
    }
}

// Reads the BOM if there is one; without it, the zero byte of a Latin letter
// tells the order, and little endian is what the writers that omit it use.
static void from_utf16_marked(writer_t *w, const uint8_t *data, size_t len)
{
    bool big_endian = len >= 2 && data[0] == 0 && data[1] != 0;
    if (len >= 2 && ((data[0] == 0xfe && data[1] == 0xff)
                     || (data[0] == 0xff && data[1] == 0xfe))) {
        big_endian = data[0] == 0xfe;
        data += 2;
        len -= 2;
    }
    from_utf16(w, data, len, big_endian);
}

void aka_text_decode(aka_text_encoding_t encoding, const uint8_t *data, size_t len,
                     char out[AKA_TAGS_TEXT_BYTES])
{
    writer_t w = {.out = out};
    switch (encoding) {
    case AKA_TEXT_UTF16:
        from_utf16_marked(&w, data, len);
        break;
    case AKA_TEXT_UTF16BE:
        from_utf16(&w, data, len, true);
        break;
    case AKA_TEXT_UTF8:
        from_utf8(&w, data, len);
        break;
    default:
        from_latin1(&w, data, len);
        break;
    }
    while (w.used > 0 && out[w.used - 1] == ' ') {
        w.used--;
    }
    out[w.used] = '\0';
}
