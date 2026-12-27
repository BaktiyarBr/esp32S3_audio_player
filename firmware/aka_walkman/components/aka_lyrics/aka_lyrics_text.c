// Latin-1, UTF-16 and UTF-8 to clean UTF-8, and lines of limited length. Plain
// C, tested on the host.
#include <string.h>

#include "aka_lyrics_priv.h"
#include "esp_heap_caps.h"

#define REPLACEMENT '?'

void *aka_lyrics_alloc(size_t bytes)
{
    void *memory = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return memory != NULL ? memory : heap_caps_malloc(bytes, MALLOC_CAP_DEFAULT);
}

size_t aka_lyrics_unit(aka_lyrics_encoding_t encoding)
{
    return encoding == AKA_LYRICS_UTF16 || encoding == AKA_LYRICS_UTF16BE ? 2 : 1;
}

// Writes one character; returns the bytes it took.
static size_t put(char *out, uint32_t code)
{
    if ((code < 0x20 && code != '\n' && code != '\r') || (code >= 0x7f && code < 0xa0)) {
        code = ' ';
    }
    const size_t length = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    static const uint8_t lead[] = {0, 0x00, 0xc0, 0xe0, 0xf0};
    for (size_t i = length - 1; i > 0; i--) {
        out[i] = (char)(0x80 | (code & 0x3f));
        code >>= 6;
    }
    out[0] = (char)(lead[length] | code);
    return length;
}

static size_t from_latin1(const uint8_t *data, size_t len, char *out)
{
    size_t used = 0;
    for (size_t i = 0; i < len && data[i] != 0; i++) {
        used += put(out + used, data[i]);
    }
    return used;
}

// The character at data[0]; returns the bytes it took, at least 1.
static size_t next_utf8(const uint8_t *data, size_t len, uint32_t *code)
{
    static const uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
    const uint8_t lead = data[0];
    const size_t length = lead < 0x80                   ? 1
                          : lead >= 0xc2 && lead <= 0xdf ? 2
                          : lead >= 0xe0 && lead <= 0xef ? 3
                          : lead >= 0xf0 && lead <= 0xf4 ? 4
                                                         : 0;
    *code = REPLACEMENT;
    if (length == 0 || length > len) {
        return 1;
    }
    uint32_t value = length == 1 ? lead : lead & (0x7fu >> length);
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

static size_t from_utf8(const uint8_t *data, size_t len, char *out)
{
    if (len >= 3 && memcmp(data, "\xef\xbb\xbf", 3) == 0) {
        data += 3;
        len -= 3;
    }
    size_t used = 0;
    for (size_t i = 0; i < len && data[i] != 0;) {
        uint32_t code = 0;
        i += next_utf8(data + i, len - i, &code);
        used += put(out + used, code);
    }
    return used;
}

static uint32_t unit_at(const uint8_t *p, bool big_endian)
{
    return big_endian ? (uint32_t)p[0] << 8 | p[1] : (uint32_t)p[1] << 8 | p[0];
}

static size_t from_utf16(const uint8_t *data, size_t len, bool big_endian, char *out)
{
    size_t used = 0;
    for (size_t i = 0; i + 1 < len; i += 2) {
        uint32_t code = unit_at(data + i, big_endian);
        if (code == 0) {
            break;
        }
        if (code >= 0xd800 && code <= 0xdbff && i + 3 < len) {
            const uint32_t low = unit_at(data + i + 2, big_endian);
            if (low >= 0xdc00 && low <= 0xdfff) {
                code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
                i += 2;
            }
        }
        used += put(out + used, code >= 0xd800 && code <= 0xdfff ? REPLACEMENT : code);
    }
    return used;
}

size_t aka_lyrics_decode(aka_lyrics_encoding_t encoding, const uint8_t *data, size_t len,
                         bool *big_endian, char *out)
{
    size_t used = 0;
    switch (encoding) {
    case AKA_LYRICS_UTF16:
        if (len >= 2 && ((data[0] == 0xfe && data[1] == 0xff)
                         || (data[0] == 0xff && data[1] == 0xfe))) {
            *big_endian = data[0] == 0xfe;
            data += 2;
            len -= 2;
        }
        used = from_utf16(data, len, *big_endian, out);
        break;
    case AKA_LYRICS_UTF16BE:
        used = from_utf16(data, len, true, out);
        break;
    case AKA_LYRICS_UTF8:
        used = from_utf8(data, len, out);
        break;
    default:
        used = from_latin1(data, len, out);
        break;
    }
    out[used] = '\0';
    return used;
}

void aka_lyrics_buffer_clear(aka_lyrics_buffer_t *buffer)
{
    buffer->bytes = 0;
    buffer->chars = 0;
    buffer->text[0] = '\0';
}

void aka_lyrics_buffer_add(aka_lyrics_buffer_t *buffer, const char *text, size_t len)
{
    for (size_t i = 0; i < len && buffer->chars < AKA_LYRICS_LINE_CHARS;) {
        size_t bytes = 1;
        while (bytes < 4 && i + bytes < len && ((uint8_t)text[i + bytes] & 0xc0) == 0x80) {
            bytes++;
        }
        const char first = text[i] == '\n' || text[i] == '\r' ? ' ' : text[i];
        if (buffer->bytes > 0 || first != ' ') {
            buffer->text[buffer->bytes] = first;
            memcpy(buffer->text + buffer->bytes + 1, text + i + 1, bytes - 1);
            buffer->bytes += bytes;
            buffer->chars++;
        }
        i += bytes;
    }
    buffer->text[buffer->bytes] = '\0';
}
