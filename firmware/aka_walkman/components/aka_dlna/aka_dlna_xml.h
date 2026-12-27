// The little XML that UPnP needs: finding an element by its local name, reading
// its text and attributes, and writing text safely. It is not an XML parser:
// there is no DTD, no entity but the five predefined ones and numbers, nothing
// is ever fetched, and every call is one pass over the text. Plain C, tested on
// the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// A part of a document; it is not terminated.
typedef struct {
    const char *at;
    size_t len;
} aka_xml_span_t;

// false for a document that declares a DTD or entities: nothing of it is read.
bool aka_xml_safe(const char *doc, size_t len);

// The first element whose name, without its prefix, is `name`: `inner` gets its
// content (empty for <name/>), `tag` (NULL allowed) its start tag without the
// angle brackets. Comments and CDATA are passed over. false: there is none, or
// it is not closed.
bool aka_xml_find(aka_xml_span_t doc, const char *name, aka_xml_span_t *inner,
                  aka_xml_span_t *tag);

// The text of `raw` with its references resolved (CDATA taken as it is), as a
// string. false: it did not fit, and `out` is then cut at a whole character.
bool aka_xml_text(aka_xml_span_t raw, char *out, size_t size);

// The value of attribute `name` of a start tag, as a string. false: there is
// none, or it did not fit.
bool aka_xml_attribute(aka_xml_span_t tag, const char *name, char *out, size_t size);

// Appends `text` to the string in `out` with &<>"' written as references and
// control characters dropped. false: it did not fit; nothing is then added.
bool aka_xml_append_escaped(char *out, size_t size, const char *text);
// The same without escaping.
bool aka_xml_append(char *out, size_t size, const char *text);
