// The now-playing screen ("now"), the main screen of the player. Everything but
// aka_np_port.c is plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_events.h"
#include "aka_queue.h"
#include "aka_session.h"
#include "aka_tags.h"

#define AKA_NP_SCREEN "now"
#define AKA_NP_VOLUME_STEP_UP_MAX 4 // of one knob event, so it cannot jump loud
#define AKA_NP_TIME_BYTES 12        // "999:59" and a sign
#define AKA_NP_ROW_BYTES 32         // a row of fixed text, 21 characters at most

// ---------------- text (aka_np_format.c) ----------------

// What a file holds, where its extension does not say.
typedef enum {
    AKA_NP_KIND_UNKNOWN,
    AKA_NP_KIND_AAC,
    AKA_NP_KIND_ALAC,
    AKA_NP_KIND_VORBIS,
    AKA_NP_KIND_OPUS,
    AKA_NP_KIND_FLAC,
} aka_np_kind_t;

// The format badge from a session's format text, "EXT bits/kHz": "FLAC 24/96",
// "DSD64", "MP3". A text of another shape is kept as it is.
void aka_np_badge(char *out, size_t size, const char *format, aka_np_kind_t kind);
// "1:32". Minutes are not split into hours and stop at 999:59.
void aka_np_time(char *out, size_t size, uint32_t seconds);
// "[=====>-----]" with `inner` characters between the brackets; no head if the
// length of the track is unknown (0).
void aka_np_bar(char *out, size_t size, int inner, uint32_t position_ms, uint32_t duration_ms);

// ---------------- what kind of file (aka_np_sniff.c) ----------------

// AAC or ALAC in an MP4, the codec in an Ogg or a Matroska; AKA_NP_KIND_UNKNOWN
// for any other file and for one that cannot be read. Reads the card.
aka_np_kind_t aka_np_sniff(const char *path);

// ---------------- tags and cover (aka_np_media.c) ----------------

// What the card says about the local file that plays.
typedef struct {
    char title[AKA_TAGS_TEXT_BYTES]; // "" if the session's title is to be shown
    char artist[AKA_TAGS_TEXT_BYTES];
    char album[AKA_TAGS_TEXT_BYTES];
    aka_np_kind_t kind;
    bool has_cover;
    uint8_t cover[AKA_TAGS_COVER_BYTES];
} aka_np_media_t;

// The local player started this file (NULL: something that is not a file). Any
// task; reads nothing.
void aka_np_media_playing(const char *path, uint16_t cue_track);
// Reads what the last call asked for, if that has not been done. Takes as long
// as the card and the cover need. One task only.
void aka_np_media_serve(void);
// What is known about the file that plays. False if nothing is, yet.
bool aka_np_media_get(aka_np_media_t *out);
void aka_np_media_reset(void); // host tests

// ---------------- what the screen shows (aka_np_view.c) ----------------

// Gathered for one frame. The text and cover pointers point into the struct, so
// do not copy it. Large: keep it off the stack.
typedef struct {
    aka_session_info_t session;
    aka_np_media_t media;
    const char *title;
    const char *artist;
    const char *album;
    const uint8_t *cover; // NULL without one
    char badge[AKA_SESSION_FORMAT_MAX];
    int volume;
    int battery_percent; // or AKA_SOC_UNKNOWN
    bool charging;
    size_t queue_length;
} aka_np_view_t;

void aka_np_view_gather(aka_np_view_t *view);
// Changes when what the screen shows does; the position counts in seconds.
uint32_t aka_np_view_signature(const aka_np_view_t *view);

// ---------------- drawing (aka_np_draw.c), in the UI task only ----------------

// The text layout (14 x 6), the dense one (21 x 8, with the cover), or what is
// shown when nothing plays.
void aka_np_draw(const aka_np_view_t *view, bool dense);
// Scrolling starts again with the next draw.
void aka_np_draw_restart(void);

// ---------------- the screen (aka_np_screen.c) ----------------

void aka_np_screen_reset(void); // host tests: back to the text layout

// ---------------- hardware and RTOS (aka_np_port.c, faked by the host tests)

void aka_np_port_lock(void);
void aka_np_port_unlock(void);
// There is something for aka_np_media_serve().
void aka_np_port_wake(void);
// The screen became visible, or stopped being it.
void aka_np_port_visible(bool visible);
