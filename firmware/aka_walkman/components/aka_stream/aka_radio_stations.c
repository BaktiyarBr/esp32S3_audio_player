// The station list: an M3U file with "#EXTINF:-1,<name>" before each address,
// and "#AKA:FAV" for a favourite (a comment to other players). Lines that are
// not ours are kept as they are. Plain C, tested on the host.
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_radio.h"
#include "aka_stream_url.h"

#define HEADER "#EXTM3U"
#define NAME_MARK "#EXTINF:"
#define FAVOURITE_MARK "#AKA:FAV"
#define LINE_BYTES (AKA_STREAM_URL_MAX + 64)
#define PATH_BYTES 128
// Comment lines in front of an address are held until it is seen.
#define HELD_BYTES 1024

// Without the line ending and what trails.
static void trim(char *line)
{
    size_t len = strlen(line);
    while (len > 0 && isspace((unsigned char)line[len - 1])) {
        line[--len] = '\0';
    }
}

static const char *unmarked(const char *line)
{
    return strncmp(line, "\xef\xbb\xbf", 3) == 0 ? line + 3 : line;
}

// The address of the line, or NULL: then it is a comment, empty or nonsense.
static const char *address_of(const char *line)
{
    aka_url_t url;
    return line[0] != '#' && aka_url_parse(line, &url) ? line : NULL;
}

// The name in "#EXTINF:-1,<name>", or NULL.
static const char *name_of(const char *line)
{
    if (strncmp(line, NAME_MARK, strlen(NAME_MARK)) != 0) {
        return NULL;
    }
    const char *comma = strchr(line, ',');
    return comma != NULL && comma[1] != '\0' ? comma + 1 : NULL;
}

// Cut at a character's start, not inside one.
static void copy_name(char *out, size_t size, const char *name)
{
    size_t len = strlen(name);
    if (len >= size) {
        len = size - 1;
        while (len > 0 && ((unsigned char)name[len] & 0xc0) == 0x80) {
            len--;
        }
    }
    memcpy(out, name, len);
    out[len] = '\0';
}

// The rest of a line longer than the buffer (it is never an entry): copied to
// `out` byte for byte, or dropped.
static void pass_rest(FILE *in, FILE *out)
{
    int c = 0;
    while (c != '\n' && (c = fgetc(in)) != EOF) {
        if (out != NULL) {
            fputc(c, out);
        }
    }
}

// The next line, or its start with `*cut` set.
static bool next_line(FILE *in, char *line, size_t size, bool *cut)
{
    if (fgets(line, (int)size, in) == NULL) {
        return false;
    }
    *cut = strchr(line, '\n') == NULL && strlen(line) + 1 == size;
    return true;
}

// What reading needs, off the caller's stack: the UI task's is small.
typedef struct {
    char line[LINE_BYTES];
    aka_station_t next;
} reading_t;

static void take_line(reading_t *reading, aka_station_t *stations, size_t *count)
{
    trim(reading->line);
    const char *text = unmarked(reading->line);
    const char *name = name_of(text);
    aka_station_t *next = &reading->next;
    if (name != NULL) {
        copy_name(next->name, sizeof(next->name), name);
    } else if (strcmp(text, FAVOURITE_MARK) == 0) {
        next->favourite = true;
    } else if (address_of(text) != NULL) {
        snprintf(next->url, sizeof(next->url), "%.*s", AKA_STREAM_URL_MAX - 1, text);
        if (next->name[0] == '\0') {
            aka_url_t parsed;
            aka_url_parse(next->url, &parsed);
            copy_name(next->name, sizeof(next->name), parsed.host);
        }
        stations[(*count)++] = *next;
        *next = (aka_station_t){0};
    }
}

size_t aka_stations_load(const char *path, aka_station_t *stations, size_t max)
{
    reading_t *reading = calloc(1, sizeof(*reading));
    FILE *file = reading != NULL ? fopen(path, "r") : NULL;
    size_t count = 0;
    bool cut = false;
    while (file != NULL && count < max
           && next_line(file, reading->line, sizeof(reading->line), &cut)) {
        if (cut) {
            pass_rest(file, NULL);
            continue;
        }
        take_line(reading, stations, &count);
    }
    if (file != NULL) {
        fclose(file);
    }
    free(reading);
    return count;
}

// The folder of the file, if it is not there.
static void make_folder(const char *path)
{
    char folder[PATH_BYTES];
    snprintf(folder, sizeof(folder), "%s", path);
    char *slash = strrchr(folder, '/');
    if (slash != NULL && slash != folder) {
        *slash = '\0';
        (void)mkdir(folder, 0775); // EEXIST is the usual answer
    }
}

static size_t count_of(const char *path)
{
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return 0;
    }
    char line[LINE_BYTES];
    size_t count = 0;
    bool cut = false;
    while (next_line(file, line, sizeof(line), &cut)) {
        if (cut) {
            pass_rest(file, NULL);
            continue;
        }
        trim(line);
        count += address_of(unmarked(line)) != NULL ? 1 : 0;
    }
    fclose(file);
    return count;
}

// A name is one line.
static bool clean_name(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    for (const unsigned char *at = (const unsigned char *)name; *at != '\0'; at++) {
        if (*at < ' ') {
            return false;
        }
    }
    return true;
}

// Whether the file is empty, and whether it ends inside a line.
static void look_at_end(const char *path, bool *empty, bool *open_line)
{
    *empty = true;
    *open_line = false;
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return;
    }
    if (fseek(file, -1, SEEK_END) == 0) {
        *empty = false;
        *open_line = fgetc(file) != '\n';
    }
    fclose(file);
}

esp_err_t aka_stations_add(const char *path, const char *name, const char *url)
{
    aka_url_t parsed;
    if (!clean_name(name) || url == NULL || !aka_url_parse(url, &parsed)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (count_of(path) >= AKA_RADIO_STATIONS_MAX) {
        return ESP_ERR_NO_MEM;
    }
    make_folder(path);
    bool empty = false;
    bool open_line = false;
    look_at_end(path, &empty, &open_line);
    FILE *file = fopen(path, "a");
    if (file == NULL) {
        return ESP_FAIL;
    }
    char kept[AKA_STREAM_NAME_MAX];
    copy_name(kept, sizeof(kept), name);
    const int written = fprintf(file, "%s%s" NAME_MARK "-1,%s\n%s\n", empty ? HEADER "\n" : "",
                                open_line ? "\n" : "", kept, url);
    const bool closed = fclose(file) == 0;
    return written > 0 && closed ? ESP_OK : ESP_FAIL;
}

typedef struct {
    size_t index; // of the entry to change
    bool remove;
    bool favourite; // else: whether it gets the mark
} change_t;

typedef struct {
    FILE *out;
    size_t len;
    char line[LINE_BYTES];
    char held[HELD_BYTES]; // the lines in front of the next address
} holder_t;

static void flush(holder_t *holder)
{
    fwrite(holder->held, 1, holder->len, holder->out);
    holder->len = 0;
}

static void hold(holder_t *holder, const char *line)
{
    const size_t len = strlen(line);
    if (holder->len + len + 1 > sizeof(holder->held)) {
        flush(holder);
    }
    memcpy(holder->held + holder->len, line, len);
    holder->len += len;
    holder->held[holder->len++] = '\n';
}

// Writes the entry that ends with this address as `change` wants it.
static void entry(holder_t *holder, const char *line, size_t at, const change_t *change)
{
    if (at != change->index) {
        flush(holder);
        fprintf(holder->out, "%s\n", line);
        return;
    }
    if (change->remove) {
        // Only its own lines go: the file's first one stays.
        const bool headed = holder->len > strlen(HEADER)
                            && strncmp(unmarked(holder->held), HEADER, strlen(HEADER)) == 0;
        holder->len = 0;
        if (headed) {
            fprintf(holder->out, HEADER "\n");
        }
        return;
    }
    flush(holder);
    fprintf(holder->out, "%s%s\n", change->favourite ? FAVOURITE_MARK "\n" : "", line);
}

// Takes the favourite mark out of the held lines of the entry that changes.
static void unmark(holder_t *holder)
{
    char *mark = NULL;
    const size_t len = strlen(FAVOURITE_MARK) + 1;
    holder->held[holder->len < HELD_BYTES ? holder->len : HELD_BYTES - 1] = '\0';
    while ((mark = strstr(holder->held, FAVOURITE_MARK "\n")) != NULL) {
        memmove(mark, mark + len, holder->len - (size_t)(mark - holder->held) - len + 1);
        holder->len -= len;
    }
}

// Copies the list to `holder->out` with one entry changed. Returns how many
// entries it had.
static size_t copy(FILE *in, holder_t *holder, const change_t *change)
{
    size_t count = 0;
    bool cut = false;
    while (next_line(in, holder->line, sizeof(holder->line), &cut)) {
        if (cut) {
            flush(holder);
            fputs(holder->line, holder->out);
            pass_rest(in, holder->out);
            continue;
        }
        trim(holder->line);
        if (address_of(unmarked(holder->line)) == NULL) {
            hold(holder, holder->line);
            continue;
        }
        if (count == change->index && !change->remove) {
            unmark(holder);
        }
        entry(holder, holder->line, count++, change);
    }
    flush(holder);
    return count;
}

// Puts the new list in place of the old one, or drops it.
static esp_err_t replace(const char *path, const char *temporary, bool sound, size_t count,
                         const change_t *change)
{
    if (!sound || change->index >= count) {
        unlink(temporary);
        return change->index >= count ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }
    // FAT cannot rename over a file.
    if (unlink(path) != 0) {
        return ESP_FAIL;
    }
    if (change->remove && count == 1) {
        unlink(temporary);
        return ESP_OK;
    }
    return rename(temporary, path) == 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t rewrite(const char *path, const change_t *change)
{
    FILE *in = fopen(path, "r");
    if (in == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    char temporary[PATH_BYTES];
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    holder_t *holder = calloc(1, sizeof(*holder));
    if (holder != NULL) {
        holder->out = fopen(temporary, "w");
    }
    if (holder == NULL || holder->out == NULL) {
        fclose(in);
        free(holder);
        return ESP_FAIL;
    }
    const size_t count = copy(in, holder, change);
    fclose(in);
    const bool written = !ferror(holder->out);
    const bool closed = fclose(holder->out) == 0;
    free(holder);
    return replace(path, temporary, written && closed, count, change);
}

esp_err_t aka_stations_remove(const char *path, size_t index)
{
    const change_t change = {.index = index, .remove = true};
    return rewrite(path, &change);
}

esp_err_t aka_stations_set_favourite(const char *path, size_t index, bool favourite)
{
    const change_t change = {.index = index, .favourite = favourite};
    return rewrite(path, &change);
}
