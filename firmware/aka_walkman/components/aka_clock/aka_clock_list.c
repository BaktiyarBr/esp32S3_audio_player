// The files of an alarm's folder or playlist. Plain C, tested on the host.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_clock_list.h"

#define NAME_BYTES 256

static const char *const AUDIO[] = {".flac", ".mp3", ".wav", ".aac",  ".m4a", ".ogg", ".opus",
                                    ".aiff", ".aif", ".ape", ".wv",   ".wma", ".dsf", ".dff"};

static bool ends_with(const char *name, const char *end)
{
    const size_t length = strlen(name);
    const size_t tail = strlen(end);
    return length > tail && strcasecmp(name + length - tail, end) == 0;
}

static bool is_audio(const char *name)
{
    for (size_t i = 0; i < sizeof(AUDIO) / sizeof(AUDIO[0]); i++) {
        if (ends_with(name, AUDIO[i])) {
            return name[0] != '.'; // ._x.mp3 and the like are not audio
        }
    }
    return false;
}

bool aka_clock_is_playlist(const char *path)
{
    return ends_with(path, ".m3u") || ends_with(path, ".m3u8");
}

static bool is_file(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

typedef char name_t[NAME_BYTES];

static int by_name(const void *a, const void *b)
{
    return strcasecmp(*(const name_t *)a, *(const name_t *)b);
}

static size_t list_folder(const char *path, aka_clock_add_fn add, void *ctx, char *full)
{
    name_t *names = aka_clock_port_alloc(AKA_CLOCK_LIST_MAX * sizeof(*names));
    DIR *dir = names != NULL ? opendir(path) : NULL;
    size_t count = 0;
    for (struct dirent *entry; dir != NULL && count < AKA_CLOCK_LIST_MAX &&
                               (entry = readdir(dir)) != NULL;) {
        if (is_audio(entry->d_name) && strlen(entry->d_name) < NAME_BYTES) {
            strcpy(names[count++], entry->d_name);
        }
    }
    if (dir != NULL) {
        closedir(dir);
        qsort(names, count, sizeof(*names), by_name);
    }
    size_t taken = 0;
    for (size_t i = 0; i < count; i++) {
        const int length = snprintf(full, AKA_CLOCK_PATH_MAX, "%s/%s", path, names[i]);
        if (length < 0 || length >= AKA_CLOCK_PATH_MAX || !is_file(full)) {
            continue;
        }
        if (!add(ctx, full)) {
            break;
        }
        taken++;
    }
    aka_clock_port_free(names);
    return taken;
}

// A line of a playlist as a path. Entries are relative to the playlist's
// folder; false for a comment, an address or a path that does not fit.
static bool resolve(const char *playlist, char *line, char *full)
{
    if ((unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB &&
        (unsigned char)line[2] == 0xBF) {
        line += 3; // a byte order mark
    }
    line[strcspn(line, "\r\n")] = '\0';
    if (line[0] == '\0' || line[0] == '#' || strstr(line, "://") != NULL) {
        return false;
    }
    for (char *at = line; *at != '\0'; at++) {
        *at = *at == '\\' ? '/' : *at;
    }
    int length = 0;
    if (strncmp(line, "/sdcard/", 8) == 0) {
        length = snprintf(full, AKA_CLOCK_PATH_MAX, "%s", line);
    } else if (line[0] == '/') {
        length = snprintf(full, AKA_CLOCK_PATH_MAX, "/sdcard%s", line);
    } else {
        const char *slash = strrchr(playlist, '/');
        const int folder = slash != NULL ? (int)(slash - playlist) : 0;
        length = snprintf(full, AKA_CLOCK_PATH_MAX, "%.*s/%s", folder, playlist, line);
    }
    return length > 0 && length < AKA_CLOCK_PATH_MAX;
}

static size_t list_playlist(const char *path, aka_clock_add_fn add, void *ctx, char *full)
{
    char *line = aka_clock_port_alloc(AKA_CLOCK_PATH_MAX);
    FILE *file = line != NULL ? fopen(path, "r") : NULL;
    size_t taken = 0;
    while (file != NULL && taken < AKA_CLOCK_LIST_MAX &&
           fgets(line, AKA_CLOCK_PATH_MAX, file) != NULL) {
        if (!resolve(path, line, full) || !is_file(full)) {
            continue;
        }
        if (!add(ctx, full)) {
            break;
        }
        taken++;
    }
    if (file != NULL) {
        fclose(file);
    }
    aka_clock_port_free(line);
    return taken;
}

size_t aka_clock_list(const char *path, aka_clock_add_fn add, void *ctx)
{
    char *full = aka_clock_port_alloc(AKA_CLOCK_PATH_MAX);
    if (full == NULL) {
        return 0;
    }
    const size_t taken = aka_clock_is_playlist(path) ? list_playlist(path, add, ctx, full)
                                                     : list_folder(path, add, ctx, full);
    aka_clock_port_free(full);
    return taken;
}
