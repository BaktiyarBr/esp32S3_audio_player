// Diffie-Hellman over the 768-bit group 1 of RFC 2409 with the generator 2, as
// the Spotify protocols use it. mbedTLS offers no groups this small, hence its
// own few lines. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SP_DH_BYTES 96

// 2 ^ secret mod p.
void aka_sp_dh_public(const uint8_t secret[AKA_SP_DH_BYTES], uint8_t out[AKA_SP_DH_BYTES]);

// peer ^ secret mod p, without leading zero bytes; *out_len gets its length.
// false for a peer key that is empty, longer than the group or not in 2..p-2.
bool aka_sp_dh_shared(const uint8_t secret[AKA_SP_DH_BYTES], const uint8_t *peer, size_t peer_len,
                      uint8_t out[AKA_SP_DH_BYTES], size_t *out_len);
