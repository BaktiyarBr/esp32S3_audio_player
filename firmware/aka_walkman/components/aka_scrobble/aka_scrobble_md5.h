// MD5 (RFC 1321), only for Last.fm's request signature, which asks for it. Plain
// C, tested on the host: the same code signs on the board.
#pragma once

#include <stddef.h>

#define AKA_SCROBBLE_MD5_HEX_BYTES 33 // 32 digits and the terminator

// The digest of `data` as lower-case hex.
void aka_scrobble_md5_hex(const void *data, size_t length,
                          char hex[AKA_SCROBBLE_MD5_HEX_BYTES]);
