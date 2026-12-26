// Named tag values into the aka_tags_t fields. Plain C, tested on the host.
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aka_tags_priv.h"

#define NUMBER_MAX 65535
#define FRONT_COVER 3

void aka_field_text(char field[AKA_TAGS_TEXT_BYTES], const char *value)
{
    if (field[0] == '\0') {
        aka_text_decode(AKA_TEXT_UTF8, (const uint8_t *)value, strlen(value), field);
    }
}

// The digits at `text`, or 0.
static uint16_t number(const char *text)
{
    unsigned long value = 0;
    for (; *text >= '0' && *text <= '9' && value <= NUMBER_MAX; text++) {
        value = value * 10 + (unsigned long)(*text - '0');
    }
    return value <= NUMBER_MAX ? (uint16_t)value : 0;
}

static void set_number(uint16_t *field, const char *value)
{
    if (*field == 0) {
        *field = number(value);
    }
}

// "3" or "3/9".
static void set_pair(uint16_t *index, uint16_t *total, const char *value)
{
    const char *slash = strchr(value, '/');
    set_number(index, value);
    if (slash != NULL) {
        set_number(total, slash + 1);
    }
}

static void set_gain(float *field, bool *has, const char *value)
{
    if (*has) {
        return;
    }
    char *end = NULL;
    const float parsed = strtof(value, &end); // stops before " dB"
    if (end != value && isfinite(parsed)) {
        *field = parsed;
        *has = true;
    }
}

static bool apply_text(aka_tags_t *tags, const char *key, const char *value)
{
    const struct {
        const char *key;
        char *field;
    } text[] = {
        {"TITLE", tags->title},
        {"ARTIST", tags->artist},
        {"ALBUM", tags->album},
        {"ALBUMARTIST", tags->album_artist},
        {"ALBUM ARTIST", tags->album_artist},
        {"GENRE", tags->genre},
    };
    for (size_t i = 0; i < sizeof(text) / sizeof(text[0]); i++) {
        if (strcasecmp(key, text[i].key) == 0) {
            aka_field_text(text[i].field, value);
            return true;
        }
    }
    return false;
}

static bool apply_number(aka_tags_t *tags, const char *key, const char *value)
{
    if (strcasecmp(key, "TRACKNUMBER") == 0 || strcasecmp(key, "TRACK") == 0) {
        set_pair(&tags->track, &tags->track_total, value);
    } else if (strcasecmp(key, "TRACKTOTAL") == 0 || strcasecmp(key, "TOTALTRACKS") == 0) {
        set_number(&tags->track_total, value);
    } else if (strcasecmp(key, "DISCNUMBER") == 0 || strcasecmp(key, "DISC") == 0) {
        set_pair(&tags->disc, &tags->disc_total, value);
    } else if (strcasecmp(key, "DISCTOTAL") == 0 || strcasecmp(key, "TOTALDISCS") == 0) {
        set_number(&tags->disc_total, value);
    } else if (strcasecmp(key, "DATE") == 0 || strcasecmp(key, "YEAR") == 0) {
        set_number(&tags->year, value); // "2001-05-04" is 2001
    } else {
        return false;
    }
    return true;
}

void aka_field_apply(aka_tags_t *tags, const char *key, const char *value)
{
    if (apply_text(tags, key, value) || apply_number(tags, key, value)) {
        return;
    }
    if (strcasecmp(key, "REPLAYGAIN_TRACK_GAIN") == 0) {
        set_gain(&tags->track_gain.gain_db, &tags->track_gain.has_gain, value);
    } else if (strcasecmp(key, "REPLAYGAIN_TRACK_PEAK") == 0) {
        set_gain(&tags->track_gain.peak, &tags->track_gain.has_peak, value);
    } else if (strcasecmp(key, "REPLAYGAIN_ALBUM_GAIN") == 0) {
        set_gain(&tags->album_gain.gain_db, &tags->album_gain.has_gain, value);
    } else if (strcasecmp(key, "REPLAYGAIN_ALBUM_PEAK") == 0) {
        set_gain(&tags->album_gain.peak, &tags->album_gain.has_peak, value);
    }
}

void aka_field_picture(aka_tags_t *tags, const aka_tags_picture_t *picture)
{
    const bool better = picture->type == FRONT_COVER && tags->picture.type != FRONT_COVER;
    if (picture->length > 0 && (tags->picture.length == 0 || better)) {
        tags->picture = *picture;
    }
}
