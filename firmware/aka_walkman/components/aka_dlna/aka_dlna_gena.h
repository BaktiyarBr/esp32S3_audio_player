// GENA: who has subscribed to the events of which service, and the NOTIFY
// requests for them. A subscriber can only have events sent to its own address:
// a callback that names another host is refused, so that the player cannot be
// made to send requests to anyone else. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dlna_desc.h"
#include "aka_dlna_http.h"

#define AKA_DLNA_SUBS_MAX 8
#define AKA_DLNA_SID_MAX 48
#define AKA_DLNA_CALLBACK_PATH_MAX 192
#define AKA_DLNA_SUB_TIMEOUT_S 1800 // the longest, and what is given by default
#define AKA_DLNA_SUB_TIMEOUT_MIN_S 60
#define AKA_DLNA_NOTIFY_FAILURES 3 // in a row: the subscriber is gone

typedef struct {
    bool used;
    bool due;  // there is something to tell
    bool busy; // a NOTIFY is on its way
    aka_dlna_service_t service;
    char sid[AKA_DLNA_SID_MAX];
    unsigned char ip[4];
    uint16_t port;
    char path[AKA_DLNA_CALLBACK_PATH_MAX];
    uint32_t seq;
    uint32_t renewed_ms;
    uint32_t timeout_s;
    unsigned failures;
} aka_dlna_sub_t;

typedef struct {
    aka_dlna_sub_t subs[AKA_DLNA_SUBS_MAX];
    uint32_t serial;
} aka_dlna_gena_t;

// A SUBSCRIBE (new, or a renewal) from `peer`. Returns the HTTP status; with
// 200 `extra` gets the SID and TIMEOUT lines. `random` goes into a new SID.
int aka_dlna_gena_subscribe(aka_dlna_gena_t *gena, aka_dlna_service_t service,
                            const aka_dlna_request_t *request, const unsigned char peer[4],
                            uint32_t now_ms, uint32_t random, char *extra, size_t size);
int aka_dlna_gena_unsubscribe(aka_dlna_gena_t *gena, aka_dlna_service_t service,
                              const aka_dlna_request_t *request, const unsigned char peer[4]);

// The state of `service` changed: its subscribers are to be told.
void aka_dlna_gena_changed(aka_dlna_gena_t *gena, aka_dlna_service_t service);
// The next subscriber with something to be told and no NOTIFY on its way, or
// -1. Subscriptions that have run out are dropped here.
int aka_dlna_gena_next(aka_dlna_gena_t *gena, uint32_t now_ms);
// The NOTIFY for subscriber `index` with `body`; marks it as on its way. Its
// length, 0 if it did not fit.
size_t aka_dlna_gena_notify(aka_dlna_gena_t *gena, int index, const char *body, size_t body_len,
                            char *out, size_t size);
// How the NOTIFY to `sid` in place `index` went.
void aka_dlna_gena_done(aka_dlna_gena_t *gena, int index, const char *sid, bool delivered);
size_t aka_dlna_gena_count(const aka_dlna_gena_t *gena);
