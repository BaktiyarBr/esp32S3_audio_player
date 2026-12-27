#include <string.h>

#include "aka_sp_text.h"

#define JSON_DEPTH_MAX 16
#define KEY_BYTES 48
#define ID_CHARS 22

static const char BASE64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t aka_sp_base64_encode(const void *data, size_t len, char *out, size_t size)
{
    const uint8_t *in = data;
    if (size < AKA_SP_BASE64_SIZE(len)) {
        if (size > 0) {
            out[0] = '\0';
        }
        return 0;
    }
    size_t at = 0;
    for (size_t i = 0; i < len; i += 3) {
        const size_t left = len - i;
        const uint32_t three = (uint32_t)in[i] << 16
                               | (left > 1 ? (uint32_t)in[i + 1] << 8 : 0u)
                               | (left > 2 ? (uint32_t)in[i + 2] : 0u);
        out[at++] = BASE64[(three >> 18) & 63];
        out[at++] = BASE64[(three >> 12) & 63];
        out[at++] = left > 1 ? BASE64[(three >> 6) & 63] : '=';
        out[at++] = left > 2 ? BASE64[three & 63] : '=';
    }
    out[at] = '\0';
    return at;
}

static int sextet(char c)
{
    const char *found = c != '\0' ? strchr(BASE64, c) : NULL;
    return found != NULL ? (int)(found - BASE64) : -1;
}

bool aka_sp_base64_decode(const char *text, size_t len, uint8_t *out, size_t size,
                          size_t *out_len)
{
    *out_len = 0;
    while (len > 0 && text[len - 1] == '=') {
        len--;
    }
    if (len % 4 == 1) {
        return false;
    }
    uint32_t bits = 0;
    int held = 0;
    size_t at = 0;
    for (size_t i = 0; i < len; i++) {
        const int value = sextet(text[i]);
        if (value < 0) {
            return false;
        }
        bits = (bits << 6) | (uint32_t)value;
        held += 6;
        if (held >= 8) {
            held -= 8;
            if (at >= size) {
                return false;
            }
            out[at++] = (uint8_t)(bits >> held);
        }
    }
    *out_len = at;
    return true;
}

void aka_sp_hex(const uint8_t *data, size_t len, char *out)
{
    static const char DIGITS[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[2 * i] = DIGITS[data[i] >> 4];
        out[2 * i + 1] = DIGITS[data[i] & 15];
    }
    out[2 * len] = '\0';
}

static int base62_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 36;
    }
    return -1;
}

bool aka_sp_base62_id(const char *text, size_t len, uint8_t out[16])
{
    if (len != ID_CHARS) {
        return false;
    }
    memset(out, 0, 16);
    for (size_t i = 0; i < len; i++) {
        int carry = base62_digit(text[i]);
        if (carry < 0) {
            return false;
        }
        for (int b = 15; b >= 0; b--) {
            const int value = out[b] * 62 + carry;
            out[b] = (uint8_t)value;
            carry = value >> 8;
        }
        if (carry != 0) {
            return false;
        }
    }
    return true;
}

// ---------------- JSON ----------------

typedef struct {
    const char *at;
    const char *end;
} json_t;

static void skip_space(json_t *j)
{
    while (j->at < j->end
           && (*j->at == ' ' || *j->at == '\t' || *j->at == '\r' || *j->at == '\n')) {
        j->at++;
    }
}

static bool eat(json_t *j, char c)
{
    skip_space(j);
    if (j->at >= j->end || *j->at != c) {
        return false;
    }
    j->at++;
    return true;
}

static int hex_digit(char c)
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

typedef struct {
    char *out; // NULL: the string is only passed over
    size_t size;
    size_t len;
    bool full;
} text_t;

static void append(text_t *text, char c)
{
    if (text->out == NULL) {
        return;
    }
    if (text->len + 1 >= text->size) {
        text->full = true;
        return;
    }
    text->out[text->len++] = c;
}

static void append_code(text_t *text, unsigned code)
{
    if (code == 0 || (code >= 0xd800 && code <= 0xdfff)) {
        code = '?'; // a NUL, or half of a pair: nothing here needs them
    }
    if (code < 0x80) {
        append(text, (char)code);
    } else if (code < 0x800) {
        append(text, (char)(0xc0 | (code >> 6)));
        append(text, (char)(0x80 | (code & 63)));
    } else {
        append(text, (char)(0xe0 | (code >> 12)));
        append(text, (char)(0x80 | ((code >> 6) & 63)));
        append(text, (char)(0x80 | (code & 63)));
    }
}

static bool escape(json_t *j, text_t *text)
{
    if (j->at >= j->end) {
        return false;
    }
    const char c = *j->at++;
    switch (c) {
    case 'n': append(text, '\n'); return true;
    case 't': append(text, '\t'); return true;
    case 'r': append(text, '\r'); return true;
    case 'b': append(text, '\b'); return true;
    case 'f': append(text, '\f'); return true;
    case '"':
    case '\\':
    case '/': append(text, c); return true;
    case 'u': break;
    default: return false;
    }
    if (j->end - j->at < 4) {
        return false;
    }
    unsigned code = 0;
    for (int i = 0; i < 4; i++) {
        const int digit = hex_digit(*j->at++);
        if (digit < 0) {
            return false;
        }
        code = code * 16 + (unsigned)digit;
    }
    append_code(text, code);
    return true;
}

static bool string(json_t *j, text_t *text)
{
    if (!eat(j, '"')) {
        return false;
    }
    while (j->at < j->end) {
        const char c = *j->at++;
        if (c == '"') {
            if (text->out != NULL) {
                text->out[text->len] = '\0';
            }
            return !text->full;
        }
        if (c == '\\') {
            if (!escape(j, text)) {
                return false;
            }
        } else {
            append(text, c);
        }
    }
    return false;
}

static bool skip_value(json_t *j, int depth);

// The members or elements behind the opening bracket, up to the closing one.
static bool skip_group(json_t *j, char close, int depth)
{
    if (eat(j, close)) {
        return true;
    }
    do {
        if (close == '}') {
            text_t none = {0};
            if (!string(j, &none) || !eat(j, ':')) {
                return false;
            }
        }
        if (!skip_value(j, depth)) {
            return false;
        }
    } while (eat(j, ','));
    return eat(j, close);
}

static bool skip_value(json_t *j, int depth)
{
    skip_space(j);
    if (j->at >= j->end || depth >= JSON_DEPTH_MAX) {
        return false;
    }
    if (*j->at == '"') {
        text_t none = {0};
        return string(j, &none);
    }
    if (eat(j, '{')) {
        return skip_group(j, '}', depth + 1);
    }
    if (eat(j, '[')) {
        return skip_group(j, ']', depth + 1);
    }
    const char *start = j->at;
    while (j->at < j->end && strchr(",}] \t\r\n", *j->at) == NULL) {
        j->at++;
    }
    return j->at > start;
}

// Leaves `j` in front of the value of `key` in the outermost object.
static bool seek_key(json_t *j, const char *key)
{
    if (!eat(j, '{')) {
        return false;
    }
    do {
        char name[KEY_BYTES];
        text_t text = {.out = name, .size = sizeof(name)};
        const bool fits = string(j, &text);
        if (!fits && !text.full) {
            return false;
        }
        if (!eat(j, ':')) {
            return false;
        }
        if (fits && strcmp(name, key) == 0) {
            skip_space(j);
            return true;
        }
        if (!skip_value(j, 0)) {
            return false;
        }
    } while (eat(j, ','));
    return false;
}

bool aka_sp_json_string(const char *json, size_t len, const char *key, size_t index, char *out,
                        size_t size)
{
    if (size == 0) {
        return false;
    }
    out[0] = '\0';
    json_t j = {.at = json, .end = json + len};
    if (!seek_key(&j, key)) {
        return false;
    }
    if (eat(&j, '[')) {
        for (size_t i = 0; i < index; i++) {
            if (!skip_value(&j, 0) || !eat(&j, ',')) {
                return false;
            }
        }
    } else if (index > 0) {
        return false;
    }
    text_t text = {.out = out, .size = size};
    if (!string(&j, &text)) {
        out[0] = '\0';
        return false;
    }
    return true;
}

bool aka_sp_json_uint(const char *json, size_t len, const char *key, uint32_t *out)
{
    json_t j = {.at = json, .end = json + len};
    if (!seek_key(&j, key)) {
        return false;
    }
    uint64_t value = 0;
    const char *start = j.at;
    while (j.at < j.end && *j.at >= '0' && *j.at <= '9' && value <= UINT32_MAX) {
        value = value * 10 + (uint64_t)(*j.at++ - '0');
    }
    if (j.at == start || value > UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

bool aka_sp_json_escape(const char *text, char *out, size_t size)
{
    size_t at = 0;
    for (const char *p = text; *p != '\0'; p++) {
        const unsigned char c = (unsigned char)*p;
        const bool quoted = c == '"' || c == '\\';
        const size_t need = c < 0x20 ? 6 : quoted ? 2 : 1;
        if (at + need >= size) {
            return false;
        }
        if (c < 0x20) {
            static const char DIGITS[] = "0123456789abcdef";
            memcpy(out + at, "\\u00", 4);
            out[at + 4] = DIGITS[c >> 4];
            out[at + 5] = DIGITS[c & 15];
        } else if (quoted) {
            out[at] = '\\';
            out[at + 1] = (char)c;
        } else {
            out[at] = (char)c;
        }
        at += need;
    }
    if (at >= size) {
        return false;
    }
    out[at] = '\0';
    return true;
}

// ---------------- forms ----------------

static bool decode_value(const char *at, const char *end, char *out, size_t size)
{
    size_t len = 0;
    while (at < end) {
        int c = (unsigned char)*at++;
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (end - at < 2 || hex_digit(at[0]) < 0 || hex_digit(at[1]) < 0) {
                return false;
            }
            c = hex_digit(at[0]) * 16 + hex_digit(at[1]);
            at += 2;
        }
        if (c == 0 || len + 1 >= size) {
            return false;
        }
        out[len++] = (char)c;
    }
    out[len] = '\0';
    return true;
}

bool aka_sp_form_value(const char *body, size_t len, const char *key, char *out, size_t size)
{
    if (size == 0) {
        return false;
    }
    out[0] = '\0';
    const size_t key_len = strlen(key);
    const char *at = body;
    const char *end = body + len;
    while (at < end) {
        const char *next = memchr(at, '&', (size_t)(end - at));
        const char *stop = next != NULL ? next : end;
        if ((size_t)(stop - at) > key_len && at[key_len] == '=' && memcmp(at, key, key_len) == 0) {
            if (decode_value(at + key_len + 1, stop, out, size)) {
                return true;
            }
            out[0] = '\0';
            return false;
        }
        at = stop + 1;
    }
    return false;
}

const char *aka_sp_hidden(const char *secret)
{
    return secret != NULL && secret[0] != '\0' ? "***" : "-";
}
