// Made-up data as the app and Spotify's servers would send it, for the tests.
// No real account, key or answer is in here.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SP_FAKE_FILE_96 0x96  // first byte of the file ids of a made-up track
#define SP_FAKE_FILE_160 0xa0
#define SP_FAKE_FILE_320 0x32

// The blob of "addUser": `auth` wrapped in both layers, as base64.
void sp_fake_blob(const uint8_t *shared, size_t shared_len, const char *user,
                  const char *device_id, uint32_t type, const uint8_t *auth, size_t auth_len,
                  char *out, size_t size);

// A mercury packet with one body part, with the header part if `uri` is given.
// `final`: no more packets follow. Returns its length.
size_t sp_fake_mercury_packet(uint8_t *out, uint64_t sequence, unsigned parts, const char *uri,
                              int status, const char *body, bool final);
// A whole mercury message in one packet, the body as bytes.
size_t sp_fake_mercury(uint8_t *out, size_t size, uint64_t sequence, const char *uri,
                       int status, const void *body, size_t body_len);

// A track's metadata; `forbidden` names countries it is kept from, or NULL.
size_t sp_fake_track(uint8_t *out, size_t size, const char *title, const char *artist,
                     const char *album, uint32_t duration_ms, const char *forbidden);

// A remote control frame from `ident`. A Load or Replace carries `tracks`
// tracks, whose ids start with 1, 2, ...
size_t sp_fake_frame(uint8_t *out, size_t size, const char *ident, uint32_t type,
                     const char *recipient, unsigned tracks, uint32_t index,
                     uint32_t position_ms, uint32_t status);
