// The Shannon stream cipher with its MAC (G. Rose, Qualcomm, 2007), which
// frames the access point connection. Written after the description in cspot
// (GPL-3.0-or-later, see VENDORED.md). Plain C, tested on the host.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define AKA_SP_SHANNON_WORDS 16
#define AKA_SP_SHANNON_MAC_BYTES 4

typedef struct {
    uint32_t r[AKA_SP_SHANNON_WORDS];
    uint32_t crc[AKA_SP_SHANNON_WORDS];
    uint32_t keyed[AKA_SP_SHANNON_WORDS]; // r as the key left it
    uint32_t konst;
    uint32_t stream_word;
    uint32_t mac_word;
    int bits_left; // of stream_word
} aka_sp_shannon_t;

void aka_sp_shannon_key(aka_sp_shannon_t *s, const uint8_t *key, size_t len);
// Starts a packet: the nonce is its number, most significant byte first.
void aka_sp_shannon_nonce(aka_sp_shannon_t *s, uint32_t number);
// In place; a packet may be handed over in any number of pieces.
void aka_sp_shannon_encrypt(aka_sp_shannon_t *s, uint8_t *data, size_t len);
void aka_sp_shannon_decrypt(aka_sp_shannon_t *s, uint8_t *data, size_t len);
// Ends the packet and gives its MAC.
void aka_sp_shannon_finish(aka_sp_shannon_t *s, uint8_t mac[AKA_SP_SHANNON_MAC_BYTES]);
