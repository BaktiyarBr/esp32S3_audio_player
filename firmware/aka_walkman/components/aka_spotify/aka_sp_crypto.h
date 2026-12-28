// The primitives the protocol needs. On the board they come from mbedTLS
// (aka_sp_crypto_psa.c), in the host tests from OpenSSL.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SP_SHA1_BYTES 20

// Random bytes fit for keys.
void aka_sp_random(void *out, size_t len);

bool aka_sp_sha1(const void *data, size_t len, uint8_t out[AKA_SP_SHA1_BYTES]);
bool aka_sp_hmac_sha1(const void *key, size_t key_len, const void *data, size_t len,
                      uint8_t out[AKA_SP_SHA1_BYTES]);

// Decrypts `len` bytes (a multiple of 16) in place, AES-192 in ECB mode.
bool aka_sp_aes192_ecb_decrypt(const uint8_t key[24], uint8_t *data, size_t len);

// AES-128 in CTR mode over `len` bytes in place; `iv` is the counter block of the
// first of them.
bool aka_sp_aes128_ctr(const uint8_t key[16], const uint8_t iv[16], uint8_t *data, size_t len);
