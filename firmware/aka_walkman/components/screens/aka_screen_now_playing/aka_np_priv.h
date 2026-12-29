// The now-playing screen ("now"), the main screen of the player, with its track
// card and its volume picture, in both looks. Everything but aka_np_port.c is
// plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_bands.h"
#include "aka_events.h"
#include "aka_lcd_type.h"
#include "aka_queue.h"
#include "aka_session.h"
#include "aka_tags.h"

#define AKA_NP_SCREEN "now"
#define AKA_NP_VOLUME_STEP_UP_MAX 4 // of one knob event, so it cannot jump loud
#define AKA_NP_VOLUME_MS 1300       // the volume picture, after the last step
#define AKA_NP_FRAME_MS 66          // 15 pictures a second while something moves
#define AKA_NP_TIME_BYTES 16        // "1:02:03" and a sign
#define AKA_NP_BATTERY_LOW 15       // percent; below this the battery blinks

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
// "1:32", from an hour on "1:02:03".
void aka_np_time(char *out, size_t size, uint32_t seconds);
// The two parts of a badge: "FLAC 24/96" is "FLAC" and "24/96", "DSD64" and
// "MP3" have no second one. Both of `size` bytes.
void aka_np_split_badge(const char *badge, char *codec, char *bits, size_t size);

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
    size_t queue_length;
    bool locked;    // the buttons
    bool bluetooth; // is on
} aka_np_view_t;

void aka_np_view_gather(aka_np_view_t *view);
// Changes when what the screen shows does; the position counts in seconds.
uint32_t aka_np_view_signature(const aka_np_view_t *view);

// ---------------- one picture, in the UI task only ----------------

// What besides the view decides how the picture looks.
typedef struct {
    bool card;       // the track card is open
    bool volume;     // the volume picture is up
    bool times_hide; // paused: the dark part of the blink
    bool low_hides;  // a low battery: the dark part of its blink
    bool facts;      // Loud type: the bottom line has the format, else the artist
    uint32_t reel_ms; // how long the reels have turned
    uint8_t levels[AKA_BANDS_COUNT]; // of the letters; meaningful with `moves`
    bool moves;                      // the letters move with the levels
} aka_np_frame_t;

// The picture of the look that is chosen (aka_np_draw.c).
void aka_np_draw(const aka_np_view_t *view, const aka_np_frame_t *frame);
// Cassette's now playing and card (aka_np_cassette.c).
void aka_np_cassette_now(const aka_np_view_t *view, const aka_np_frame_t *frame);
void aka_np_cassette_card(const aka_np_view_t *view);
void aka_np_cassette_volume(int volume);
// Loud type's (aka_np_loud.c).
void aka_np_loud_now(const aka_np_view_t *view, const aka_np_frame_t *frame);
void aka_np_loud_card(const aka_np_view_t *view);
void aka_np_loud_volume(int volume);

// ---------------- text in its place (aka_np_text.c) ----------------

// The lines that may scroll; each keeps its own place.
typedef enum {
    AKA_NP_LINE_TITLE,
    AKA_NP_LINE_ARTIST,
    AKA_NP_LINE_ALBUM,
    AKA_NP_LINE_BOTTOM,
    AKA_NP_LINE_POSTER, // and the two after it
    AKA_NP_LINE_COUNT = AKA_NP_LINE_POSTER + 3,
} aka_np_line_t;

// How often a line that scrolls is drawn again.
typedef enum {
    AKA_NP_PACE_SMOOTH, // every step of it
    AKA_NP_PACE_SECOND, // once a second
    AKA_NP_PACE_GIVEN,  // as often as the screen is drawn anyway
} aka_np_pace_t;

// Every line starts from its beginning again.
void aka_np_text_restart(void);
void aka_np_text_pace(aka_np_pace_t pace);
// How far `line`, `width` wide in a box `box` wide, is scrolled now. It starts
// again when its text changes.
int aka_np_scroll(aka_np_line_t line, const char *text, int width, int box);
// Mini or bold type from the left of a box; scrolls if it is too long.
void aka_np_mini_in(aka_np_line_t line, const char *text, int x, int y, int box, aka_ink_t ink);
void aka_np_bold_in(aka_np_line_t line, const char *text, int x, int y, int box, aka_ink_t ink);
// Mini type that ends at `right`.
void aka_np_mini_right(const char *text, int right, int y, aka_ink_t ink);

// `text` in lines that each fill the width of the box (aka_np_poster.c). With
// `levels` each letter is as high as its band, in turn; NULL: all fill their line.
void aka_np_poster(const char *text, int x, int y, int width, int height, aka_ink_t ink,
                   const uint8_t levels[AKA_BANDS_COUNT]);

// ---------------- small pictures (aka_np_marks.c) ----------------

// 5 x 7 pixels.
typedef enum {
    AKA_NP_MARK_NONE,
    AKA_NP_MARK_BLUETOOTH,
    AKA_NP_MARK_WIFI,
    AKA_NP_MARK_SD,
    AKA_NP_MARK_USB,
    AKA_NP_MARK_LOCK,
} aka_np_mark_t;

// Where the sound comes from, by the session's source name.
aka_np_mark_t aka_np_source_mark(const char *source);
void aka_np_mark(aka_np_mark_t mark, int x, int y, aka_ink_t ink);
// A battery lying down, 9 x 5; AKA_SOC_UNKNOWN shows it empty.
void aka_np_battery_lying(int x, int y, int percent, aka_ink_t ink);
// Playing or paused, 3 x 5.
void aka_np_transport(bool playing, int x, int y, aka_ink_t ink);
// The cover, 32 x 32, or the Library icon without one.
void aka_np_cover(const uint8_t *cover, int x, int y);

// ---------------- the screen (aka_np_screen.c) ----------------

void aka_np_screen_reset(void); // host tests: as after boot

// ---------------- hardware and RTOS (aka_np_port.c, faked by the host tests)

void aka_np_port_lock(void);
void aka_np_port_unlock(void);
// There is something for aka_np_media_serve().
void aka_np_port_wake(void);
// The screen became visible, or stopped being it.
void aka_np_port_visible(bool visible);
// Whether Bluetooth is on; false in a build without it. Any task.
bool aka_np_port_bluetooth_on(void);
