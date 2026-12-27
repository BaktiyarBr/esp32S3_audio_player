// What is sent to the two services and what their answers mean. Plain C, tested
// on the host. Nothing here logs: the bodies hold the user's tokens.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "aka_scrobble_entry.h"
#include "aka_scrobble_md5.h"

#define AKA_SCROBBLE_LB 0x1u
#define AKA_SCROBBLE_LASTFM 0x2u
#define AKA_SCROBBLE_SERVICES 2
#define AKA_SCROBBLE_BATCH_MAX 50
// Room for a batch of the longest entries in either form.
#define AKA_SCROBBLE_BODY_BYTES (160 * 1024)

// The tokens and where they go; "" for what is not set.
typedef struct {
    char lb_token[128];
    char lastfm_session[128];
    char lastfm_key[128];
    char lastfm_secret[128];
    char url[128]; // tests: a server that stands in for both
} aka_scrobble_config_t;

typedef struct {
    const char *name;
    const char *value;
} aka_scrobble_param_t;

typedef enum {
    AKA_SCROBBLE_OK,
    AKA_SCROBBLE_REJECTED, // the entries are at fault: do not send them again
    AKA_SCROBBLE_RETRY,    // later
    AKA_SCROBBLE_AUTH,     // the token or key is at fault: keep the entries
} aka_scrobble_result_t;

// The services that have everything they need.
unsigned aka_scrobble_configured(const aka_scrobble_config_t *config);
// "lb" or "lastfm".
const char *aka_scrobble_service_name(unsigned service);
void aka_scrobble_url(const aka_scrobble_config_t *config, unsigned service, char *out,
                      size_t size);

// Last.fm's signature: the parameters in the order of their names, each name
// followed by its value, then the secret; MD5 of that. `params` is put in that
// order. `scratch` holds the joined text. False if it does not fit.
bool aka_scrobble_signature(aka_scrobble_param_t *params, size_t count, const char *secret,
                            char *scratch, size_t size,
                            char hex[AKA_SCROBBLE_MD5_HEX_BYTES]);

// The JSON of ListenBrainz's submit-listens. `now_playing`: one entry, no time.
// Returns the length, 0 if it does not fit.
size_t aka_scrobble_body_lb(const aka_scrobble_entry_t *entries, size_t count, bool now_playing,
                            char *body, size_t size);
// The signed form of track.scrobble, or of track.updateNowPlaying. `scratch` is
// of `size` too. Returns the length, 0 if it does not fit or without memory.
size_t aka_scrobble_body_lastfm(const aka_scrobble_config_t *config,
                                const aka_scrobble_entry_t *entries, size_t count,
                                bool now_playing, char *body, char *scratch, size_t size);

// `status` 0: no answer. `*ignored` (NULL allowed): how many of an accepted
// batch Last.fm says it will not show.
aka_scrobble_result_t aka_scrobble_classify(unsigned service, int status, const char *answer,
                                            unsigned *ignored);
