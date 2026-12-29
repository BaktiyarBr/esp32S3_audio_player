// M3U/M3U8, PLS and CUE files to queue entries. UTF-8. Plain C and POSIX file
// calls, tested on the host.
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_player_priv.h"
#include "esp_log.h"

#define LINE_MAX_BYTES (AKA_QUEUE_PATH_MAX + 64) // a path and what stands around it
#define CARD_ROOT "/sdcard"
#define CUE_FRAMES_PER_SECOND 75
#define MS_PER_SECOND 1000
#define SECONDS_PER_MINUTE 60
#define BOM "\xEF\xBB\xBF"

typedef struct {
    const char *playlist; // its path, for relative entries
    aka_player_add_fn add;
    aka_player_playlist_result_t *result;
} load_t;

// The next line without its end and outer blanks; a line longer than `line` is
// skipped. false at the end of the file.
static bool next_line(FILE *file, char *line, size_t size, char **text)
{
    while (fgets(line, (int)size, file) != NULL) {
        size_t len = strlen(line);
        if (len + 1 == size && line[len - 1] != '\n') {
            int c = fgetc(file);
            while (c != EOF && c != '\n') {
                c = fgetc(file);
            }
            continue;
        }
        while (len > 0 && isspace((unsigned char)line[len - 1])) {
            line[--len] = '\0';
        }
        char *start = strncmp(line, BOM, strlen(BOM)) == 0 ? line + strlen(BOM) : line;
        while (isspace((unsigned char)*start)) {
            start++;
        }
        *text = start;
        return true;
    }
    return false;
}

static bool is_file(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

// Removes "." and ".." segments of an absolute or relative path, in place.
static void normalise(char *path)
{
    const bool absolute = path[0] == '/';
    char *out = path + (absolute ? 1 : 0);
    char *const root = out;
    const char *in = out;
    while (*in != '\0') {
        const size_t len = strcspn(in, "/");
        const bool more = in[len] == '/';
        if (len == 2 && in[0] == '.' && in[1] == '.' && out > root) {
            out--; // the '/' behind the previous segment
            while (out > root && out[-1] != '/') {
                out--;
            }
        } else if (len > 0 && !(len == 1 && in[0] == '.')) {
            memmove(out, in, len);
            out += len;
            if (more) {
                *out++ = '/';
            }
        }
        in += len + (more ? 1 : 0);
    }
    *out = '\0';
}

// The file that `ref` of the playlist names, in `out`. false if it is not there.
// `out` then holds what was looked for.
static bool resolve(const char *playlist, const char *ref, char *out, size_t size)
{
    char name[LINE_MAX_BYTES];
    snprintf(name, sizeof(name), "%s", ref);
    for (char *c = name; *c != '\0'; c++) {
        *c = *c == '\\' ? '/' : *c;
    }
    const bool drive = isalpha((unsigned char)name[0]) && name[1] == ':';
    const char *path = drive ? name + 2 : name;
    int len = 0;
    if (path[0] == '/' || strstr(path, "://") != NULL) {
        len = snprintf(out, size, "%s", path);
    } else {
        const char *slash = strrchr(playlist, '/');
        const int dir = slash == NULL ? 0 : (int)(slash - playlist + 1);
        len = snprintf(out, size, "%.*s%s", dir, playlist, path);
    }
    if (len < 0 || (size_t)len >= size) {
        return false;
    }
    if (strstr(path, "://") != NULL) {
        return false; // a URL: not for the local player
    }
    normalise(out);
    if (is_file(out)) {
        return true;
    }
    // "/Music/a.flac" written on a computer means the root of the card.
    char on_card[AKA_QUEUE_PATH_MAX];
    if (path[0] != '/'
        || (size_t)snprintf(on_card, sizeof(on_card), CARD_ROOT "%s", out) >= sizeof(on_card)
        || !is_file(on_card)) {
        return false;
    }
    snprintf(out, size, "%s", on_card);
    return true;
}

static void skip_missing(load_t *load, const char *path)
{
    ESP_LOGW(AKA_PLAYER_TAG, "missing file=%s", path);
    load->result->missing++;
}

static esp_err_t emit(load_t *load, const aka_queue_entry_t *entry)
{
    const esp_err_t err = load->add(entry);
    if (err == ESP_OK) {
        load->result->added++;
    }
    return err;
}

static esp_err_t add_ref(load_t *load, const char *ref)
{
    aka_queue_entry_t entry = {0};
    if (!resolve(load->playlist, ref, entry.path, sizeof(entry.path))) {
        skip_missing(load, entry.path[0] != '\0' ? entry.path : ref);
        return ESP_OK;
    }
    return emit(load, &entry);
}

static esp_err_t load_m3u(load_t *load, FILE *file)
{
    char line[LINE_MAX_BYTES];
    char *text = NULL;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && next_line(file, line, sizeof(line), &text)) {
        if (text[0] != '\0' && text[0] != '#') {
            err = add_ref(load, text);
        }
    }
    return err;
}

// "File<n>=<path>", in the order of the file.
static esp_err_t load_pls(load_t *load, FILE *file)
{
    char line[LINE_MAX_BYTES];
    char *text = NULL;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && next_line(file, line, sizeof(line), &text)) {
        if (strncasecmp(text, "File", 4) != 0 || !isdigit((unsigned char)text[4])) {
            continue;
        }
        const char *value = strchr(text, '=');
        if (value != NULL && value[1] != '\0') {
            err = add_ref(load, value + 1);
        }
    }
    return err;
}

// ---------------- CUE ----------------

typedef struct {
    char file[AKA_QUEUE_PATH_MAX]; // of the FILE line in force
    bool file_found;
    unsigned track; // TRACK waiting for its INDEX 01, 0: none
    bool holding;   // `held` waits for where it ends
    aka_queue_entry_t held;
} cue_t;

// What follows `keyword` and blanks, or NULL if the line is something else.
static const char *after(const char *text, const char *keyword)
{
    const size_t len = strlen(keyword);
    if (strncasecmp(text, keyword, len) != 0 || !isspace((unsigned char)text[len])) {
        return NULL;
    }
    text += len;
    while (isspace((unsigned char)*text)) {
        text++;
    }
    return text;
}

// The name of `FILE "name" TYPE` or `FILE name TYPE`.
static void cue_file(load_t *load, cue_t *cue, const char *rest)
{
    char name[LINE_MAX_BYTES];
    const char *start = rest;
    const char *end = NULL;
    if (*start == '"') {
        start++;
        end = strrchr(start, '"');
    } else {
        end = strrchr(start, ' ');
    }
    const int len = end != NULL ? (int)(end - start) : (int)strlen(start);
    snprintf(name, sizeof(name), "%.*s", len, start);
    cue->file[0] = '\0';
    cue->file_found = resolve(load->playlist, name, cue->file, sizeof(cue->file));
    if (!cue->file_found) {
        ESP_LOGW(AKA_PLAYER_TAG, "missing file=%s", cue->file[0] != '\0' ? cue->file : name);
    }
}

static esp_err_t cue_flush(load_t *load, cue_t *cue)
{
    if (!cue->holding) {
        return ESP_OK;
    }
    cue->holding = false;
    return emit(load, &cue->held);
}

// INDEX 01 of the waiting track: the one before it, in the same file, ends here.
static esp_err_t cue_start(load_t *load, cue_t *cue, uint32_t start_ms)
{
    const unsigned track = cue->track;
    cue->track = 0;
    if (cue->holding && strcmp(cue->held.path, cue->file) == 0 && start_ms > cue->held.start_ms) {
        cue->held.end_ms = start_ms;
    }
    const esp_err_t err = cue_flush(load, cue);
    if (!cue->file_found) {
        load->result->missing++;
        return err;
    }
    cue->held = (aka_queue_entry_t){.cue_track = (uint16_t)track, .start_ms = start_ms};
    memcpy(cue->held.path, cue->file, sizeof(cue->held.path));
    cue->holding = true;
    return err;
}

static esp_err_t cue_line(load_t *load, cue_t *cue, const char *text)
{
    const char *rest = after(text, "FILE");
    if (rest != NULL) {
        cue_file(load, cue, rest);
        return ESP_OK;
    }
    rest = after(text, "TRACK");
    if (rest != NULL) {
        unsigned track = 0;
        char type[8] = "";
        const bool audio = sscanf(rest, "%u %7s", &track, type) == 2
                           && strcasecmp(type, "AUDIO") == 0 && track <= UINT16_MAX;
        cue->track = audio ? track : 0;
        return ESP_OK;
    }
    rest = after(text, "INDEX");
    unsigned index = 0;
    unsigned minutes = 0;
    unsigned seconds = 0;
    unsigned frames = 0;
    if (rest == NULL || cue->track == 0
        || sscanf(rest, "%u %u:%u:%u", &index, &minutes, &seconds, &frames) != 4 || index != 1
        || minutes > 10000 || seconds >= SECONDS_PER_MINUTE || frames >= CUE_FRAMES_PER_SECOND) {
        return ESP_OK;
    }
    // To the nearest millisecond.
    const uint32_t start_ms = (minutes * SECONDS_PER_MINUTE + seconds) * MS_PER_SECOND
                              + (frames * MS_PER_SECOND + CUE_FRAMES_PER_SECOND / 2)
                                    / CUE_FRAMES_PER_SECOND;
    return cue_start(load, cue, start_ms);
}

static esp_err_t load_cue(load_t *load, FILE *file)
{
    char line[LINE_MAX_BYTES];
    char *text = NULL;
    cue_t cue = {0};
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && next_line(file, line, sizeof(line), &text)) {
        err = cue_line(load, &cue, text);
    }
    return err == ESP_OK ? cue_flush(load, &cue) : err;
}

typedef esp_err_t (*parser_t)(load_t *load, FILE *file);

static parser_t parser_for(const char *path)
{
    static const struct {
        const char *extension;
        parser_t parse;
    } formats[] = {{".m3u", load_m3u}, {".m3u8", load_m3u}, {".pls", load_pls}, {".cue", load_cue}};
    const char *dot = strrchr(path, '.');
    for (size_t i = 0; dot != NULL && i < sizeof(formats) / sizeof(formats[0]); i++) {
        if (strcasecmp(dot, formats[i].extension) == 0) {
            return formats[i].parse;
        }
    }
    return NULL;
}

esp_err_t aka_player_playlist_load(const char *path, aka_player_add_fn add,
                                   aka_player_playlist_result_t *result)
{
    if (path == NULL || add == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *result = (aka_player_playlist_result_t){0};
    const parser_t parse = parser_for(path);
    if (parse == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    load_t load = {.playlist = path, .add = add, .result = result};
    esp_err_t err = parse(&load, file);
    if (err == ESP_OK && ferror(file)) {
        err = ESP_FAIL;
    }
    fclose(file);
    return err;
}
