// Credentials, and the blob that the Spotify app hands over on the local network
// (zeroconf "addUser"). No password is involved. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_SP_USER_MAX 64    // with the terminator
#define AKA_SP_AUTH_MAX 512   // of the reusable or handed-over auth data
#define AKA_SP_BLOB_TEXT_MAX 1536 // of the blob as the app sends it, base64
#define AKA_SP_DEVICE_ID_CHARS 40

typedef struct {
    char user[AKA_SP_USER_MAX];
    uint32_t auth_type; // as the access point knows it
    uint8_t auth[AKA_SP_AUTH_MAX];
    size_t auth_len; // 0: there are no credentials
} aka_sp_creds_t;

// `shared` is the Diffie-Hellman secret with the app, `blob` the base64 text of
// the form field, `device_id` the id this player told the app. false for
// anything that is damaged, too long or signed with another key; *out is then
// all zero.
bool aka_sp_blob_decode(const uint8_t *shared, size_t shared_len, const char *blob,
                        const char *user, const char *device_id, aka_sp_creds_t *out);
