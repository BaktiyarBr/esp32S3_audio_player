// The renderer as a whole: it answers the server's requests, hands the player
// task its jobs, takes in what comes of them, moves the volume and tells the
// subscribers. Everything here runs in one task; the other side is reached
// through aka_dlna_ports_t. Plain C, tested on the host over loopback.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dlna_av.h"

#define AKA_DLNA_PORT 49152
#define AKA_DLNA_NAME_MAX 64 // the friendly name, with the terminator
#define AKA_DLNA_NOTIFY_GAP_MS 200 // events are not sent closer together

// A job for the player task, complete in itself: it is copied into a queue.
typedef struct {
    aka_dlna_do_t act;
    unsigned play_id;
    uint32_t seek_ms;
    uint32_t duration_ms; // as the metadata says; 0 if it does not
    char uri[AKA_DLNA_URI_MAX];
    char mime[AKA_DLNA_MIME_MAX];
    char title[AKA_DLNA_TEXT_MAX];
    char artist[AKA_DLNA_TEXT_MAX];
    char album[AKA_DLNA_TEXT_MAX];
} aka_dlna_job_t;

typedef struct {
    void *ctx;
    // false: it could not be queued.
    bool (*job)(void *ctx, const aka_dlna_job_t *job);
    int (*volume)(void *ctx); // the player's, 0..100
    void (*set_volume)(void *ctx, int percent);
    // Where the player is in our source; false while it is not there.
    bool (*position)(void *ctx, uint32_t *position_ms, uint32_t *duration_ms);
} aka_dlna_ports_t;

typedef struct {
    uint32_t address; // network byte order
    uint32_t netmask;
    uint16_t port;
    const char *udn;  // kept, not copied
    const char *name; // copied
    void *(*alloc)(size_t bytes);
    void (*release)(void *memory);
    uint32_t (*now_ms)(void);
    uint32_t (*random)(void);
} aka_dlna_config_t;

typedef struct aka_dlna aka_dlna_t;

// NULL without memory or if the port cannot be listened on.
aka_dlna_t *aka_dlna_open(const aka_dlna_config_t *config, const aka_dlna_ports_t *ports);
void aka_dlna_close(aka_dlna_t *dlna); // NULL is allowed
void aka_dlna_step(aka_dlna_t *dlna, uint32_t wait_ms);
// The network is back, or the address has changed: the server starts anew. The
// transport and the subscriptions stay. false: it could not be opened; to be
// tried again.
bool aka_dlna_network(aka_dlna_t *dlna, uint32_t address, uint32_t netmask);
uint16_t aka_dlna_port(const aka_dlna_t *dlna);

// What the player task says of job `play_id`: code 0, or the UPnP error.
void aka_dlna_opened(aka_dlna_t *dlna, unsigned play_id, int code, uint32_t duration_ms);
void aka_dlna_sought(aka_dlna_t *dlna, unsigned play_id, int code);
// The player let go of the source: the end, a key, or another sound.
void aka_dlna_closed(aka_dlna_t *dlna, unsigned play_id);
// The player was paused or resumed.
void aka_dlna_paused(aka_dlna_t *dlna, bool paused);
// Gives the player's volume back to its user (see aka_dlna_volume.h).
void aka_dlna_give_back(aka_dlna_t *dlna);
// For the log and tests.
aka_dlna_state_t aka_dlna_state(const aka_dlna_t *dlna);
