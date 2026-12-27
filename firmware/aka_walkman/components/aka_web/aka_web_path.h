// Card paths as clients send them. Plain C, tested on the host.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define AKA_WEB_ROOT "/sdcard"
#define AKA_WEB_PATH_MAX 512 // "/sdcard/..." with the terminator
#define AKA_WEB_NAME_MAX 255 // bytes of one name

typedef enum {
    AKA_WEB_PATH_OK,
    AKA_WEB_PATH_BAD,       // "..", a name too long or with a character FAT has not
    AKA_WEB_PATH_FORBIDDEN, // the player's own folder, /.aka
} aka_web_path_t;

// Percent-decodes the first `len` bytes of a path. false for a broken escape, an
// encoded NUL, or a result that does not fit.
bool aka_web_url_decode(const char *in, size_t len, char *out, size_t size);

// Encodes a path for a link: everything but unreserved characters and '/'.
// false if it does not fit.
bool aka_web_url_encode(const char *in, char *out, size_t size);

// Turns a decoded card path ("/Music/a.flac", "Music//a/") into
// "/sdcard/Music/a.flac". The card itself is "/sdcard". Every name is checked;
// on anything but AKA_WEB_PATH_OK `out` is "".
aka_web_path_t aka_web_path_make(const char *rel, char *out, size_t size);

bool aka_web_path_is_root(const char *full);

// The part of a made path below the card, "/" for the card itself.
const char *aka_web_path_rel(const char *full);

// `path` is `dir` or lies inside it; ASCII case is ignored, as FAT does.
bool aka_web_path_within(const char *path, const char *dir);

// Text is well-formed UTF-8.
bool aka_web_utf8_valid(const char *text);
