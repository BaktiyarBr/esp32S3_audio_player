// Plain C, tested on the host.
#include <stdlib.h>
#include <string.h>

#include "aka_mpd_proto.h"

#define MS_PER_SECOND 1000
#define SECONDS_MAX (UINT32_MAX / MS_PER_SECOND - 1)
#define PORT_MAX 65535
#define GREETING "OK MPD "

// Appends to a line that is being built. `ok` goes false once something did not
// fit, and then nothing more is added.
typedef struct {
    char *out;
    size_t size;
    size_t used;
    bool ok;
} line_t;

static void put(line_t *line, char c)
{
    if (line->ok && line->used + 1 < line->size) {
        line->out[line->used++] = c;
    } else {
        line->ok = false;
    }
}

static void put_text(line_t *line, const char *text)
{
    for (; *text != '\0'; text++) {
        put(line, *text);
    }
}

static void put_quoted(line_t *line, const char *text)
{
    put(line, ' ');
    put(line, '"');
    for (; *text != '\0'; text++) {
        if (*text == '\n' || *text == '\r') {
            line->ok = false;
            return;
        }
        if (*text == '"' || *text == '\\') {
            put(line, '\\');
        }
        put(line, *text);
    }
    put(line, '"');
}

bool aka_mpd_command(char *out, size_t size, const char *verb, const char *const *args,
                     size_t count, const char *bare)
{
    line_t line = {.out = out, .size = size, .ok = size > 0};
    put_text(&line, verb);
    for (size_t i = 0; i < count; i++) {
        put_quoted(&line, args[i]);
    }
    if (bare != NULL) {
        put(&line, ' ');
        put_text(&line, bare);
    }
    put(&line, '\n');
    if (size > 0) {
        out[line.ok ? line.used : 0] = '\0';
    }
    return line.ok;
}

aka_mpd_line_t aka_mpd_line(char *line, const char **key, const char **value)
{
    if (strcmp(line, "OK") == 0) {
        return AKA_MPD_LINE_OK;
    }
    if (strncmp(line, "ACK ", 4) == 0) {
        return AKA_MPD_LINE_ACK;
    }
    char *colon = strstr(line, ": ");
    if (colon == NULL || colon == line) {
        return AKA_MPD_LINE_OTHER;
    }
    *colon = '\0';
    *key = line;
    *value = colon + 2;
    return AKA_MPD_LINE_PAIR;
}

const char *aka_mpd_ack_text(const char *line)
{
    const char *brace = strchr(line, '}');
    if (brace == NULL) {
        return line;
    }
    for (brace++; *brace == ' '; brace++) {
    }
    return brace;
}

bool aka_mpd_greeting(const char *line, char *version, size_t size)
{
    const size_t length = strlen(GREETING);
    if (strncmp(line, GREETING, length) != 0) {
        return false;
    }
    aka_mpd_copy(version, size, line + length);
    return true;
}

// 1..65535, or 0.
static uint16_t port_of(const char *text)
{
    char *end = NULL;
    const long number = strtol(text, &end, 10);
    const bool good = end != text && *end == '\0' && number > 0 && number <= PORT_MAX;
    return good ? (uint16_t)number : 0;
}

bool aka_mpd_address(const char *text, char host[AKA_MPD_HOST_BYTES], uint16_t *port)
{
    const char *start = text;
    const char *end = NULL;
    const char *tail = NULL; // ":port", if given
    if (*text == '[') {
        start = text + 1;
        end = strchr(start, ']');
        if (end == NULL || (end[1] != '\0' && end[1] != ':')) {
            return false;
        }
        tail = end[1] == ':' ? end + 1 : NULL;
    } else {
        const char *colon = strchr(text, ':');
        // More than one colon: an IPv6 address without a port.
        tail = colon != NULL && strchr(colon + 1, ':') == NULL ? colon : NULL;
        end = tail != NULL ? tail : text + strlen(text);
    }
    const size_t length = (size_t)(end - start);
    if (length == 0 || length >= AKA_MPD_HOST_BYTES) {
        return false;
    }
    const uint16_t number = tail != NULL ? port_of(tail + 1) : AKA_MPD_DEFAULT_PORT;
    if (number == 0) {
        return false;
    }
    memcpy(host, start, length);
    host[length] = '\0';
    *port = number;
    return true;
}

uint32_t aka_mpd_seconds_ms(const char *text)
{
    char *end = NULL;
    const double seconds = strtod(text, &end);
    if (end == text || !(seconds > 0) || seconds > (double)SECONDS_MAX) {
        return 0;
    }
    return (uint32_t)(seconds * MS_PER_SECOND + 0.5);
}

static int number_of(const char *text, int otherwise)
{
    char *end = NULL;
    const long number = strtol(text, &end, 10);
    return end != text && number >= 0 && number <= INT32_MAX ? (int)number : otherwise;
}

void aka_mpd_status_field(aka_mpd_status_t *status, const char *key, const char *value)
{
    if (strcmp(key, "state") == 0) {
        status->state = strcmp(value, "play") == 0    ? AKA_MPD_PLAYING
                        : strcmp(value, "pause") == 0 ? AKA_MPD_PAUSED
                                                      : AKA_MPD_STOPPED;
    } else if (strcmp(key, "song") == 0) {
        status->song_pos = number_of(value, -1);
    } else if (strcmp(key, "songid") == 0) {
        status->song_id = number_of(value, -1);
    } else if (strcmp(key, "elapsed") == 0) {
        status->elapsed_ms = aka_mpd_seconds_ms(value);
    } else if (strcmp(key, "duration") == 0) {
        status->duration_ms = aka_mpd_seconds_ms(value);
    } else if (strcmp(key, "volume") == 0) {
        status->volume = number_of(value, -1);
    } else if (strcmp(key, "playlistlength") == 0) {
        status->queue_length = (unsigned)number_of(value, 0);
    }
}

void aka_mpd_song_field(aka_mpd_song_t *song, const char *key, const char *value)
{
    if (strcmp(key, "file") == 0) {
        aka_mpd_copy(song->file, sizeof(song->file), value);
    } else if (strcmp(key, "Title") == 0) {
        aka_mpd_copy(song->title, sizeof(song->title), value);
    } else if (strcmp(key, "Artist") == 0 && song->artist[0] == '\0') {
        aka_mpd_copy(song->artist, sizeof(song->artist), value);
    } else if (strcmp(key, "Album") == 0 && song->album[0] == '\0') {
        aka_mpd_copy(song->album, sizeof(song->album), value);
    } else if (strcmp(key, "Name") == 0 && song->album[0] == '\0') {
        aka_mpd_copy(song->album, sizeof(song->album), value); // a station's name
    } else if (strcmp(key, "duration") == 0) {
        song->duration_ms = aka_mpd_seconds_ms(value);
    }
}

void aka_mpd_copy(char *out, size_t size, const char *text)
{
    if (size == 0) {
        return;
    }
    size_t length = strlen(text);
    if (length >= size) {
        length = size - 1;
        // Back to the start of the character that would be cut.
        while (length > 0 && ((unsigned char)text[length] & 0xC0) == 0x80) {
            length--;
        }
    }
    memcpy(out, text, length);
    out[length] = '\0';
}

const char *aka_mpd_basename(const char *uri)
{
    const char *slash = strrchr(uri, '/');
    return slash != NULL && slash[1] != '\0' ? slash + 1 : uri;
}
