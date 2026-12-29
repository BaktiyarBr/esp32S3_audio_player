// The renderer itself: the transport state, the actions of the three services,
// what they ask the player to do, and the text of the events. It touches
// nothing outside its own struct; one task owns it. Plain C, tested on the
// host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_dlna_desc.h"
#include "aka_dlna_volume.h"
#include "aka_dlna_xml.h"

#define AKA_DLNA_URI_MAX 1024     // with the terminator
#define AKA_DLNA_META_MAX 6144    // metadata that is kept and given back
#define AKA_DLNA_TEXT_MAX 128     // title, artist, album
#define AKA_DLNA_MIME_MAX 96
#define AKA_DLNA_REPLY_MAX 16384  // room for any reply or event below

// UPnP error codes.
#define AKA_DLNA_ERR_ACTION 401
#define AKA_DLNA_ERR_ARGS 402
#define AKA_DLNA_ERR_FAILED 501
#define AKA_DLNA_ERR_TRANSITION 701
#define AKA_DLNA_ERR_NO_CONTENT 702
#define AKA_DLNA_ERR_SEEK_MODE 710
#define AKA_DLNA_ERR_SEEK_TARGET 711
#define AKA_DLNA_ERR_MIME 714
#define AKA_DLNA_ERR_NOT_FOUND 716
#define AKA_DLNA_ERR_SPEED 717
#define AKA_DLNA_ERR_INSTANCE 718

typedef enum {
    AKA_DLNA_NO_MEDIA,
    AKA_DLNA_STOPPED,
    AKA_DLNA_TRANSITIONING,
    AKA_DLNA_PLAYING,
    AKA_DLNA_PAUSED,
} aka_dlna_state_t;

// What the player task is to do for an action.
typedef enum {
    AKA_DLNA_DO_NOTHING,
    AKA_DLNA_DO_OPEN, // open `uri` and play it
    AKA_DLNA_DO_PAUSE,
    AKA_DLNA_DO_RESUME,
    AKA_DLNA_DO_STOP,
    AKA_DLNA_DO_SEEK, // to `seek_ms`
} aka_dlna_do_t;

typedef struct {
    aka_dlna_state_t state;
    bool failed; // TransportStatus: the last try did not work
    // Counts the things that were asked to play: what the player task says of
    // an earlier one is ignored.
    unsigned play_id;
    char uri[AKA_DLNA_URI_MAX];
    char metadata[AKA_DLNA_META_MAX];
    char title[AKA_DLNA_TEXT_MAX];
    char artist[AKA_DLNA_TEXT_MAX];
    char album[AKA_DLNA_TEXT_MAX];
    char mime[AKA_DLNA_MIME_MAX]; // as the metadata says, or empty
    uint32_t meta_duration_ms;    // 0 if the metadata does not say
    uint32_t duration_ms;         // of what plays
    uint32_t position_ms;
    uint32_t seek_ms; // of DO_SEEK
    aka_dlna_volume_t volume;
    unsigned news;                 // services with something to tell: 1 << service
    char address[AKA_DLNA_URI_MAX]; // of the metadata's resource, while it is read
    char work[AKA_DLNA_REPLY_MAX];  // for unescaping and escaping
} aka_dlna_av_t;

typedef struct {
    aka_dlna_do_t act;
    bool later; // the reply waits for what the player task says
} aka_dlna_todo_t;

void aka_dlna_av_init(aka_dlna_av_t *av, int player_volume);

// Answers one action of `service`. `soap_action` is the SOAPACTION header,
// `body` the request's body. `reply` (AKA_DLNA_REPLY_MAX) gets the SOAP
// document. Returns the HTTP status: 200, or 500 with a UPnP error in `reply`.
// *todo says what the player is to do; with todo->later the caller sends the
// reply only when that is done (and may then replace it by
// aka_dlna_av_fault()). `player_volume` is the player's now.
int aka_dlna_av_action(aka_dlna_av_t *av, aka_dlna_service_t service, const char *soap_action,
                       aka_xml_span_t body, int player_volume, uint32_t now_ms, char *reply,
                       aka_dlna_todo_t *todo);

// The reply for a UPnP error; returns 500.
int aka_dlna_av_fault(int code, char *reply, size_t size);

// What the player task says. A `play_id` that is not the current one is stale.
// code 0: it plays; else the UPnP error. true if it was current.
bool aka_dlna_av_opened(aka_dlna_av_t *av, unsigned play_id, int code, uint32_t duration_ms);
// The player let go of the source: the end, a key, another sound.
void aka_dlna_av_closed(aka_dlna_av_t *av, unsigned play_id);
// The player was paused or resumed, by whomever.
void aka_dlna_av_paused(aka_dlna_av_t *av, bool paused);
// Where the player is. A duration of 0 keeps the metadata's.
void aka_dlna_av_position(aka_dlna_av_t *av, uint32_t position_ms, uint32_t duration_ms);
// The volume that a control point is told has changed.
void aka_dlna_av_volume_news(aka_dlna_av_t *av);

// The body of a NOTIFY for `service`, the whole of its evented state. Its
// length, 0 if it did not fit.
size_t aka_dlna_av_event(aka_dlna_av_t *av, aka_dlna_service_t service, int player_volume,
                         char *out, size_t size);

// Reads title, artist, album, type and length from DIDL-Lite text into `av`
// (the length and type are those of the resource whose address is av->uri).
void aka_dlna_av_metadata(aka_dlna_av_t *av, const char *didl);

// "host/path" of a URL for a log: without the query, and with an address of a
// host replaced by ***.
void aka_dlna_log_url(const char *url, char *out, size_t size);
// Whether a MIME type (parameters allowed) is one that can be played; an empty
// one or "*" says nothing and passes.
bool aka_dlna_mime_playable(const char *mime);
// "H:MM:SS" with an optional ".fff".
bool aka_dlna_time_parse(const char *text, uint32_t *ms);
