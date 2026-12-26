// Decoder registry and the choice of a decoder. Plain C, tested on the host.
#include <string.h>
#include <strings.h>

#include "aka_codec_priv.h"
#include "esp_log.h"

// Sorted by name. Written only by constructors, before any task.
static aka_decoder_t *decoders;

void aka_decoder_register(aka_decoder_t *decoder)
{
    aka_decoder_t **slot = &decoders;
    while (*slot != NULL && strcmp((*slot)->name, decoder->name) <= 0) {
        slot = &(*slot)->next;
    }
    decoder->next = *slot;
    *slot = decoder;
}

// Whether `word` is one of the space separated words of `list`, in any case.
static bool in_list(const char *list, const char *word, size_t length)
{
    while (*list != '\0') {
        const size_t item = strcspn(list, " ");
        if (item == length && strncasecmp(list, word, length) == 0) {
            return true;
        }
        list += item;
        list += strspn(list, " ");
    }
    return false;
}

// A hint with a '/' is a MIME type, whose parameters are ignored; otherwise it
// is an extension, with or without its dot.
static bool matches_hint(const aka_decoder_t *decoder, const char *hint)
{
    if (hint == NULL) {
        return false;
    }
    if (strchr(hint, '/') != NULL) {
        return in_list(decoder->mime_types, hint, strcspn(hint, "; "));
    }
    const char *extension = hint[0] == '.' ? hint + 1 : hint;
    return in_list(decoder->extensions, extension, strlen(extension));
}

const aka_decoder_t *aka_codec_pick(const char *hint, const uint8_t *head, size_t len)
{
    for (const aka_decoder_t *decoder = decoders; decoder != NULL; decoder = decoder->next) {
        if (matches_hint(decoder, hint) && decoder->probe(head, len)) {
            return decoder;
        }
    }
    for (const aka_decoder_t *decoder = decoders; decoder != NULL; decoder = decoder->next) {
        if (decoder->probe(head, len)) {
            if (hint != NULL && !matches_hint(decoder, hint)) {
                ESP_LOGW(AKA_CODEC_TAG, "ext mismatch hint=%s decoder=%s", hint, decoder->name);
            }
            return decoder;
        }
    }
    return NULL;
}
