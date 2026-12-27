// The Apple Media Service's notifications. An Entity Update is the entity, the
// attribute, flags and then the value as UTF-8 text.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_ams.h"

#define HEADER_BYTES 3
#define NUMBER_BYTES 32
#define MS_PER_S 1000.0
#define PERMILLE 1000
#define RATE_LIMIT 100.0 // times normal speed; more is nonsense

enum { ENTITY_PLAYER = 0, ENTITY_TRACK = 2 };
enum { PLAYER_PLAYBACK = 1, PLAYER_VOLUME = 2 };
enum { TRACK_ARTIST = 0, TRACK_ALBUM = 1, TRACK_TITLE = 2, TRACK_DURATION = 3 };

void aka_utf8_trim(char *text)
{
    size_t length = strlen(text);
    size_t start = length;
    while (start > 0 && ((unsigned char)text[start - 1] & 0xC0) == 0x80) {
        start--;
    }
    if (start == 0) {
        text[0] = '\0'; // only continuation bytes
        return;
    }
    const unsigned char lead = (unsigned char)text[start - 1];
    const size_t wanted = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    const size_t have = length - start + 1;
    if (have < wanted) {
        text[start - 1] = '\0';
    }
}

static void copy_text(char *out, size_t size, const uint8_t *value, size_t length)
{
    const size_t kept = length < size - 1 ? length : size - 1;
    memcpy(out, value, kept);
    out[kept] = '\0';
    aka_utf8_trim(out);
}

// A number in text that ends at `length`; 0 for what is not one.
static double number(const uint8_t *value, size_t length)
{
    char text[NUMBER_BYTES];
    copy_text(text, sizeof(text), value, length);
    const double parsed = strtod(text, NULL);
    return parsed == parsed ? parsed : 0.0; // not "nan"
}

static uint32_t milliseconds(double seconds)
{
    if (!(seconds > 0.0)) {
        return 0;
    }
    const double ms = seconds * MS_PER_S + 0.5;
    return ms >= (double)UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
}

static size_t field_length(const uint8_t *value, size_t length)
{
    size_t end = 0;
    while (end < length && value[end] != ',') {
        end++;
    }
    return end;
}

// "1,1.0,12.345": the state, the speed and the elapsed seconds. An empty value
// or field means that the iPhone has nothing to say.
static void playback_info(aka_ams_state_t *state, const uint8_t *value, size_t length,
                          uint32_t now_ms)
{
    double fields[3] = {0.0, 0.0, 0.0};
    for (int i = 0; i < 3 && length > 0; i++) {
        const size_t end = field_length(value, length);
        fields[i] = number(value, end);
        const size_t used = end < length ? end + 1 : end;
        value += used;
        length -= used;
    }
    const bool known = fields[0] >= AKA_AMS_PAUSED && fields[0] <= AKA_AMS_FAST_FORWARDING;
    state->playback = known ? (aka_ams_playback_t)fields[0] : AKA_AMS_PAUSED;
    const bool sane = fields[1] >= -RATE_LIMIT && fields[1] <= RATE_LIMIT;
    state->rate_permille = sane ? (int32_t)(fields[1] * PERMILLE) : 0;
    state->elapsed_ms = milliseconds(fields[2]);
    state->reported_ms = now_ms;
}

static bool player(aka_ams_state_t *state, uint8_t attribute, const uint8_t *value,
                   size_t length, uint32_t now_ms)
{
    if (attribute == PLAYER_PLAYBACK) {
        playback_info(state, value, length, now_ms);
        return true;
    }
    if (attribute == PLAYER_VOLUME) {
        const double volume = number(value, length); // 0 to 1
        const double kept = volume < 0.0 ? 0.0 : volume > 1.0 ? 1.0 : volume;
        state->volume_percent = (int)(kept * 100.0 + 0.5);
        return true;
    }
    return false;
}

static bool track(aka_ams_state_t *state, uint8_t attribute, const uint8_t *value,
                  size_t length)
{
    switch (attribute) {
    case TRACK_ARTIST:
        copy_text(state->artist, sizeof(state->artist), value, length);
        return true;
    case TRACK_ALBUM:
        copy_text(state->album, sizeof(state->album), value, length);
        return true;
    case TRACK_TITLE:
        copy_text(state->title, sizeof(state->title), value, length);
        return true;
    case TRACK_DURATION:
        state->duration_ms = milliseconds(number(value, length));
        return true;
    default:
        return false;
    }
}

bool aka_ams_apply(aka_ams_state_t *state, const uint8_t *data, size_t length,
                   uint32_t now_ms)
{
    if (length < HEADER_BYTES) {
        return false;
    }
    const uint8_t *value = data + HEADER_BYTES;
    const size_t size = length - HEADER_BYTES;
    switch (data[0]) {
    case ENTITY_PLAYER:
        return player(state, data[1], value, size, now_ms);
    case ENTITY_TRACK:
        return track(state, data[1], value, size);
    default:
        return false; // the queue has nothing that is shown
    }
}

uint32_t aka_ams_position(const aka_ams_state_t *state, uint32_t now_ms)
{
    int64_t position = state->elapsed_ms;
    if (state->playback != AKA_AMS_PAUSED) {
        const uint32_t since = now_ms - state->reported_ms; // wraps as the clock does
        position += (int64_t)since * state->rate_permille / PERMILLE;
    }
    if (position < 0) {
        return 0;
    }
    if (state->duration_ms != 0 && position > state->duration_ms) {
        return state->duration_ms;
    }
    return position > UINT32_MAX ? UINT32_MAX : (uint32_t)position;
}

void aka_ams_session_info(const aka_ams_state_t *state, uint32_t now_ms,
                          aka_session_info_t *out)
{
    *out = (aka_session_info_t){0};
    snprintf(out->source, sizeof(out->source), "%s", AKA_AMS_SOURCE);
    // Paused, not stopped: a stopped session shows the player's own "No track".
    out->state = AKA_SESSION_PAUSED;
    if (state == NULL || state->title[0] == '\0') {
        snprintf(out->title, sizeof(out->title), "%s", AKA_AMS_IDLE);
        return;
    }
    memcpy(out->title, state->title, sizeof(out->title));
    memcpy(out->artist, state->artist, sizeof(out->artist));
    memcpy(out->album, state->album, sizeof(out->album));
    out->duration_ms = state->duration_ms;
    out->position_ms = aka_ams_position(state, now_ms);
    if (state->playback != AKA_AMS_PAUSED) {
        out->state = AKA_SESSION_PLAYING;
    }
}

uint32_t aka_ams_commands(const uint8_t *data, size_t length)
{
    uint32_t mask = 0;
    for (size_t i = 0; i < length; i++) {
        if (data[i] < 32) {
            mask |= 1u << data[i];
        }
    }
    return mask;
}
