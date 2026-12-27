// A stand-in for an access point, in memory: the other side of the key
// exchange and of the framing, with answers that a test chooses. It is not
// Spotify and knows no real account or key.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_sp_ap.h"
#include "aka_sp_spirc.h"

#define SP_SERVER_USER "made-up-user"

typedef struct {
    // ---- what it answers ----
    int login_error;     // -1: welcome
    int key_error;       // -1: a key is given
    bool silent;         // no answer to the key request
    const char *product; // NULL: none sent
    bool track_forbidden;
    // ---- what it saw ----
    unsigned connects;
    unsigned logins;
    unsigned subscriptions;
    unsigned meta_requests;
    unsigned key_requests;
    unsigned frames; // the player's
    unsigned pongs;
    bool broken;     // something did not check out
    // Of the player's last frame.
    uint32_t type;
    uint32_t status;
    uint32_t position_ms;
    uint32_t volume; // 0..65535
    bool active;
} sp_server_t;

extern sp_server_t sp_server;

void sp_server_reset(void);
// As the port's connect: a fresh connection.
void sp_server_connect(aka_sp_io_t *io);
// Sends a remote control frame to the player.
void sp_server_frame(const void *frame, size_t len);
void sp_server_ping(uint32_t seconds);
// The connection is gone.
void sp_server_drop(void);
