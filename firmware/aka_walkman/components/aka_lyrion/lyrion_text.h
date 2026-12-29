// Text from outside: the server's address as the user typed it, and the few
// fields of the server's JSON answers. No I/O; plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LYRION_HOST_MAX 64 // with the terminator

// "host" or "host:port". false for anything else; then nothing is written.
bool lyrion_text_address(const char *text, uint16_t default_port, char host[LYRION_HOST_MAX],
                         uint16_t *port);

// The string after "key": in `json`, the first one, unescaped to UTF-8 and cut
// to fit at a character boundary. false and an empty `out` if there is none.
bool lyrion_text_json_string(const char *json, const char *key, char *out, size_t size);
// The number after "key": (a quoted one too), in thousandths. false if none.
bool lyrion_text_json_milli(const char *json, const char *key, uint32_t *out);
