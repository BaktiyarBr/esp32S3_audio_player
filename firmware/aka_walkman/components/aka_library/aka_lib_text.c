// Folding and comparing names.
#include <string.h>
#include <strings.h>

#include "aka_lib_fold.h"
#include "aka_lib_priv.h"

#define COMBINING_FIRST 0x0300
#define COMBINING_LAST 0x036F

// The code point of a two or three byte UTF-8 sequence at `p`, with its length;
// 0 for anything else.
static uint32_t decode(const uint8_t *p, size_t *length)
{
    if ((p[0] & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80) {
        *length = 2;
        return (uint32_t)(p[0] & 0x1f) << 6 | (p[1] & 0x3f);
    }
    if ((p[0] & 0xf0) == 0xe0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
        *length = 3;
        return (uint32_t)(p[0] & 0x0f) << 12 | (uint32_t)(p[1] & 0x3f) << 6 | (p[2] & 0x3f);
    }
    *length = 1;
    return 0;
}

static const char *base_letters(uint32_t code)
{
    if (code >= AKA_LIB_LATIN_FIRST && code <= AKA_LIB_LATIN_LAST) {
        return aka_lib_fold_latin[code - AKA_LIB_LATIN_FIRST];
    }
    if (code >= AKA_LIB_ADDITIONAL_FIRST && code <= AKA_LIB_ADDITIONAL_LAST) {
        return aka_lib_fold_additional[code - AKA_LIB_ADDITIONAL_FIRST];
    }
    return NULL;
}

size_t aka_lib_fold(char *out, const char *text)
{
    const uint8_t *p = (const uint8_t *)text;
    size_t used = 0;
    while (*p != '\0') {
        if (*p < 0x80) {
            out[used++] = (char)(*p >= 'A' && *p <= 'Z' ? *p - 'A' + 'a' : *p);
            p++;
            continue;
        }
        size_t length = 1;
        const uint32_t code = decode(p, &length);
        const char *base = base_letters(code);
        if (base != NULL && base[0] != '\0') {
            out[used++] = base[0];
            if (base[1] != '\0') {
                out[used++] = base[1];
            }
        } else if (code < COMBINING_FIRST || code > COMBINING_LAST) {
            // A decomposed accent goes; everything else stays as it is.
            memcpy(out + used, p, length);
            used += length;
        }
        p += length;
    }
    out[used] = '\0';
    return used;
}

const char *aka_lib_skip_the(const char *folded)
{
    return strncmp(folded, "the ", 4) == 0 && folded[4] != '\0' ? folded + 4 : folded;
}

// '/' sorts before every other character, so that a folder and what is below it
// stay together.
static int path_rank(char c)
{
    if (c == '/') {
        return 1;
    }
    return (unsigned char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
}

int aka_lib_path_compare(const char *a, const char *b)
{
    size_t i = 0;
    while (a[i] != '\0' && path_rank(a[i]) == path_rank(b[i])) {
        i++;
    }
    return path_rank(a[i]) - path_rank(b[i]);
}

void aka_lib_copy_text(char *out, size_t out_size, const char *text)
{
    size_t length = strlen(text);
    if (length >= out_size) {
        length = out_size - 1;
        while (length > 0 && ((uint8_t)text[length] & 0xc0) == 0x80) {
            length--;
        }
    }
    memcpy(out, text, length);
    out[length] = '\0';
}

bool aka_lib_join(char *out, size_t out_size, const char *root, const char *name)
{
    const size_t root_length = strlen(root);
    const size_t name_length = strlen(name);
    const size_t length = root_length + (name_length > 0 ? 1 + name_length : 0);
    if (length >= out_size) {
        return false;
    }
    memcpy(out, root, root_length);
    if (name_length > 0) {
        out[root_length] = '/';
        memcpy(out + root_length + 1, name, name_length);
    }
    out[length] = '\0';
    return true;
}
