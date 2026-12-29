// Who may do what. Anyone on the network can reach the server, so every request
// passes here. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AKA_WEB_PASSWORD_MIN 8 // of one set from a browser
#define AKA_WEB_PASSWORD_MAX 63
#define AKA_WEB_TRIES 5             // wrong passwords before a pause
#define AKA_WEB_PAUSE_MS (30 * 1000u)

typedef struct {
    const char *host;          // the Host header, NULL if there is none
    const char *origin;        // Origin, likewise
    const char *fetch_site;    // Sec-Fetch-Site, likewise
    const char *authorization; // Authorization, likewise
    bool write;                // changes something
    bool from_setup_ap;        // came over the setup access point
    const char *password;      // the one that is set, "" for none
    const char *const *addresses; // the player's own, as text
    int address_count;
} aka_web_request_t;

typedef enum {
    AKA_WEB_ALLOW,
    AKA_WEB_WRONG_HOST,    // 403: asked for by a name that is not the player's
    AKA_WEB_CROSS_SITE,    // 403: another web page sent this
    AKA_WEB_NO_PASSWORD,   // 403: read only until a password is set
    AKA_WEB_ASK_PASSWORD,  // 401
    AKA_WEB_PAUSED,        // 429: too many wrong passwords
} aka_web_access_t;

// The count of wrong passwords. All zero at the start.
typedef struct {
    int wrong;
    bool paused;
    uint32_t paused_at_ms;
} aka_web_guard_t;

aka_web_access_t aka_web_access(const aka_web_request_t *request, aka_web_guard_t *guard,
                                uint32_t now_ms);

// Whether `host` (with or without a port) is a name or address of the player.
// This stops a web page from reaching it under a name of its own (DNS
// rebinding).
bool aka_web_host_ok(const char *host, const char *const *addresses, int count);

// Whether a request that changes something was not sent by another web page.
// Programs that are no browser send neither header.
bool aka_web_same_origin(const char *origin, const char *fetch_site, const char *host);

// The password of a "Basic ..." header, whatever the user name. false if there
// is none or it does not fit.
bool aka_web_basic_password(const char *authorization, char *out, size_t size);
