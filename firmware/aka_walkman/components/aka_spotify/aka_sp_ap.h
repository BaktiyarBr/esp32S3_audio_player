// The connection to a Spotify access point: the key exchange, the Shannon
// framing and the login. Plain C over two functions that move bytes, tested on
// the host against a stand-in server.
//
// The server is not authenticated: the protocol as open clients know it gives
// nothing to check it against without a key taken from Spotify's own app. See
// docs/spotify.md.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_sp_blob.h"
#include "aka_sp_shannon.h"

#define AKA_SP_AP_PAYLOAD_MAX 65535
// Work memory of a connection: a whole packet.
#define AKA_SP_AP_BUFFER_BYTES (AKA_SP_AP_PAYLOAD_MAX + 3)

typedef enum {
    AKA_SP_CMD_PING = 0x04,
    AKA_SP_CMD_AUDIO_KEY_REQUEST = 0x0c,
    AKA_SP_CMD_AUDIO_KEY = 0x0d,
    AKA_SP_CMD_AUDIO_KEY_ERROR = 0x0e,
    AKA_SP_CMD_COUNTRY = 0x1b,
    AKA_SP_CMD_PONG = 0x49,
    AKA_SP_CMD_PRODUCT_INFO = 0x50,
    AKA_SP_CMD_LOGIN = 0xab,
    AKA_SP_CMD_WELCOME = 0xac,
    AKA_SP_CMD_LOGIN_FAILED = 0xad,
    AKA_SP_CMD_MERCURY_REQUEST = 0xb2,
    AKA_SP_CMD_MERCURY_SUBSCRIBE = 0xb3,
    AKA_SP_CMD_MERCURY_EVENT = 0xb5,
} aka_sp_cmd_t;

// Error codes of a refused login, as the server numbers them.
#define AKA_SP_LOGIN_TRY_ANOTHER_AP 2
#define AKA_SP_LOGIN_PREMIUM_REQUIRED 11
#define AKA_SP_LOGIN_BAD_CREDENTIALS 12

typedef struct {
    void *ctx;
    // All of it, or false.
    bool (*write)(void *ctx, const void *data, size_t len);
    // Up to `len` bytes: the count, 0 if none came within `timeout_ms`, -1 when
    // the connection is over.
    int (*read)(void *ctx, void *data, size_t len, uint32_t timeout_ms);
} aka_sp_io_t;

typedef struct {
    aka_sp_io_t io;
    aka_sp_shannon_t send;
    aka_sp_shannon_t receive;
    uint32_t sent;
    uint32_t received;
    uint8_t *buffer; // AKA_SP_AP_BUFFER_BYTES
    bool secure;     // the keys are set
} aka_sp_ap_t;

// Exchanges keys over a fresh connection. false if the server answers anything
// else than a challenge; *error_code then holds its code, or -1.
bool aka_sp_ap_handshake(aka_sp_ap_t *ap, const aka_sp_io_t *io, uint8_t *buffer,
                         int *error_code);

bool aka_sp_ap_send(aka_sp_ap_t *ap, uint8_t command, const void *data, size_t len);

// 1: a packet (*data is valid until the next call), 0: none within `wait_ms`,
// -1: the connection is lost or a packet does not check out.
int aka_sp_ap_receive(aka_sp_ap_t *ap, uint32_t wait_ms, uint8_t *command,
                      const uint8_t **data, size_t *len);

bool aka_sp_ap_login(aka_sp_ap_t *ap, const aka_sp_creds_t *creds, const char *device_id);

// The reusable credentials of a WELCOME packet.
bool aka_sp_ap_welcome(const uint8_t *data, size_t len, aka_sp_creds_t *out);
// The code of a LOGIN_FAILED packet, or -1.
int aka_sp_ap_login_error(const uint8_t *data, size_t len);
