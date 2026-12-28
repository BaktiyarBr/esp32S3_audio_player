// The encodings that the protocol carries: base64, hex, base62 ids, the little
// JSON of the web interface and HTML forms. Every function is bounded by the
// sizes given and takes damaged input. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Room for base64 of `n` bytes, with the terminator.
#define AKA_SP_BASE64_SIZE(n) ((((n) + 2) / 3) * 4 + 1)

// Returns the length of the text, 0 if `size` is too small.
size_t aka_sp_base64_encode(const void *data, size_t len, char *out, size_t size);
// Spaces and line ends are not accepted. false for anything that is not base64
// or does not fit.
bool aka_sp_base64_decode(const char *text, size_t len, uint8_t *out, size_t size,
                          size_t *out_len);

// `out` holds 2 * len + 1.
void aka_sp_hex(const uint8_t *data, size_t len, char *out);
// The 22-character id of a "spotify:track:..." address as its 16 bytes.
bool aka_sp_base62_id(const char *text, size_t len, uint8_t out[16]);

// The string under `key` of the outermost object: itself, or element `index` of
// the array found there. false if there is none or it does not fit.
bool aka_sp_json_string(const char *json, size_t len, const char *key, size_t index, char *out,
                        size_t size);
bool aka_sp_json_uint(const char *json, size_t len, const char *key, uint32_t *out);
// `text` as the inside of a JSON string. false if it does not fit.
bool aka_sp_json_escape(const char *text, char *out, size_t size);

// The value of `key` in "a=1&b=2", decoded. false if the key is missing, the
// value does not fit, holds a NUL or has a bad escape.
bool aka_sp_form_value(const char *body, size_t len, const char *key, char *out, size_t size);

// What may be written to a log in place of a secret: "***", or "-" for none.
const char *aka_sp_hidden(const char *secret);
