// The web interface on the local network that the Spotify app talks to
// (advertised as _spotify-connect._tcp): "getInfo" tells who the player is,
// "addUser" hands over the credentials. Anyone on the network can reach it, so
// it takes one client at a time, small requests only and a few seconds at most
// for each. Plain C over BSD sockets, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_sp_blob.h"
#include "aka_sp_dh.h"

#define AKA_SP_ZC_PATH "/spotify_info"
#define AKA_SP_ZC_HEADER_MAX 2048
#define AKA_SP_ZC_BODY_MAX 4096
#define AKA_SP_ZC_REQUEST_MAX (AKA_SP_ZC_HEADER_MAX + AKA_SP_ZC_BODY_MAX)
#define AKA_SP_ZC_RESPONSE_MAX 1280
#define AKA_SP_ZC_CLIENT_MS 4000 // for one request, however slowly it comes
#define AKA_SP_NAME_MAX 32       // of the device name, with the terminator

typedef struct {
    char device_id[AKA_SP_DEVICE_ID_CHARS + 1];
    char device_name[AKA_SP_NAME_MAX];
    uint8_t secret[AKA_SP_DH_BYTES]; // this run's Diffie-Hellman key pair
    uint8_t public_key[AKA_SP_DH_BYTES];
} aka_sp_identity_t;

// Whether `len` bytes hold a whole request: its length if so, 0 if more is
// needed, else the negated HTTP status that refuses it.
int aka_sp_zc_length(const char *request, size_t len);

// Answers a whole request into `out` (at least AKA_SP_ZC_RESPONSE_MAX) and
// returns the length of the answer. *got: *creds holds what "addUser" sent.
size_t aka_sp_zc_respond(const aka_sp_identity_t *identity, const char *request, size_t len,
                         char *out, size_t size, aka_sp_creds_t *creds, bool *got);

// Ends the reading of a slow request early, or lets it go on again.
void aka_sp_zc_quit(bool quitting);

// A listening socket on `port` (0: any, *port gets it), or -1.
int aka_sp_zc_listen(uint16_t *port);

// Waits up to `wait_ms` for a client and serves it; true if it handed over
// credentials, which are then in *creds. `request` is work memory of
// AKA_SP_ZC_REQUEST_MAX bytes.
bool aka_sp_zc_serve(int listener, const aka_sp_identity_t *identity, uint32_t wait_ms,
                     char *request, aka_sp_creds_t *creds);
