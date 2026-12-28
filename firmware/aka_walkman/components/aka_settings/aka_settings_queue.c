// queue.txt: one queue entry per line, the path, and for a CUE track
// "<path>\t<track>\t<start_ms>\t<end_ms>". Written to a second file first, so
// that a power cut leaves one of the two whole. Plain C, tested on the host.
// Every call is made with the state lock held.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_settings_priv.h"
#include "esp_log.h"

#define TAG AKA_SETTINGS_TAG
#define FILE_NAME "queue.txt"
#define TEMP_NAME "queue.tmp"
#define WINDOW_STEP 100 // the saved part of a long queue moves this far at once
#define LINE_BYTES (AKA_QUEUE_PATH_MAX + 48)
#define NAME_BYTES 300
#define FNV_OFFSET 2166136261u
#define FNV_PRIME 16777619u

static char line[LINE_BYTES];
static aka_queue_entry_t entry;

size_t aka_settings_queue_window(size_t length, int current)
{
    if (length <= AKA_SETTINGS_QUEUE_SAVED_MAX || current < AKA_SETTINGS_QUEUE_SAVED_MAX) {
        return 0;
    }
    const size_t first = ((size_t)current / WINDOW_STEP - 1) * WINDOW_STEP;
    const size_t last_first = length - AKA_SETTINGS_QUEUE_SAVED_MAX;
    return first < last_first ? first : last_first;
}

static uint32_t mix(uint32_t hash, const void *bytes, size_t size)
{
    const uint8_t *byte = bytes;
    for (size_t i = 0; i < size; i++) {
        hash = (hash ^ byte[i]) * FNV_PRIME;
    }
    return hash;
}

uint32_t aka_settings_queue_hash(size_t first)
{
    uint32_t hash = FNV_OFFSET;
    for (size_t i = 0; i < AKA_SETTINGS_QUEUE_SAVED_MAX; i++) {
        if (aka_queue_get(first + i, &entry) != ESP_OK) {
            break;
        }
        hash = mix(hash, entry.path, strlen(entry.path) + 1);
        hash = mix(hash, &entry.cue_track, sizeof(entry.cue_track));
        hash = mix(hash, &entry.start_ms, sizeof(entry.start_ms));
        hash = mix(hash, &entry.end_ms, sizeof(entry.end_ms));
    }
    return hash;
}

static bool join(char *out, const char *dir, const char *name)
{
    const int length = snprintf(out, NAME_BYTES, "%s/%s", dir, name);
    return length > 0 && length < NAME_BYTES;
}

static bool write_entries(FILE *file, size_t first)
{
    for (size_t i = 0; i < AKA_SETTINGS_QUEUE_SAVED_MAX; i++) {
        if (aka_queue_get(first + i, &entry) != ESP_OK) {
            break;
        }
        const int written = entry.cue_track == 0
                                ? fprintf(file, "%s\n", entry.path)
                                : fprintf(file, "%s\t%u\t%" PRIu32 "\t%" PRIu32 "\n", entry.path,
                                          (unsigned)entry.cue_track, entry.start_ms, entry.end_ms);
        if (written < 0) {
            return false;
        }
    }
    return true;
}

static esp_err_t fail(const char *what)
{
    ESP_LOGW(TAG, "queue %s errno=%d", what, errno);
    return ESP_FAIL;
}

esp_err_t aka_settings_queue_write(const char *dir, size_t first)
{
    static char path[NAME_BYTES];
    static char temp[NAME_BYTES];
    if (!join(path, dir, FILE_NAME) || !join(temp, dir, TEMP_NAME)) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (mkdir(dir, 0775) != 0 && errno != EEXIST) {
        return fail("mkdir");
    }
    FILE *file = fopen(temp, "w");
    if (file == NULL) {
        return fail("open");
    }
    const bool written = write_entries(file, first);
    if (fclose(file) != 0 || !written) {
        return fail("write");
    }
    // FAT does not rename over a file that is there.
    if (unlink(path) != 0 && errno != ENOENT) {
        return fail("replace");
    }
    return rename(temp, path) == 0 ? ESP_OK : fail("rename");
}

// The queue entry of a line, or false for a line that holds none.
static bool parse(char *text)
{
    text[strcspn(text, "\r\n")] = '\0';
    char *fields = strchr(text, '\t');
    if (fields != NULL) {
        *fields++ = '\0';
    }
    const size_t length = strlen(text);
    if (length == 0 || length >= sizeof(entry.path)) {
        return false;
    }
    entry = (aka_queue_entry_t){0};
    memcpy(entry.path, text, length + 1);
    if (fields != NULL) {
        unsigned track = 0;
        if (sscanf(fields, "%u\t%" SCNu32 "\t%" SCNu32, &track, &entry.start_ms, &entry.end_ms) != 3
            || track > UINT16_MAX) {
            return false;
        }
        entry.cue_track = (uint16_t)track;
    }
    return true;
}

// The one that was being written stands in for one that was lost.
static FILE *open_saved(const char *dir)
{
    static char path[NAME_BYTES];
    if (!join(path, dir, FILE_NAME)) {
        return NULL;
    }
    FILE *file = fopen(path, "r");
    if (file == NULL && join(path, dir, TEMP_NAME)) {
        file = fopen(path, "r");
    }
    return file;
}

// false at the end of the file. A line that does not fit is skipped whole.
static bool next_line(FILE *file)
{
    bool cut = false;
    while (fgets(line, sizeof(line), file) != NULL) {
        const bool ends = strchr(line, '\n') != NULL || feof(file);
        if (ends && !cut) {
            return true;
        }
        cut = !ends;
    }
    return false;
}

esp_err_t aka_settings_queue_read(const char *dir)
{
    FILE *file = open_saved(dir);
    if (file == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t err = ESP_OK;
    for (size_t added = 0;
         err == ESP_OK && added < AKA_SETTINGS_QUEUE_SAVED_MAX && next_line(file);) {
        if (parse(line)) {
            err = aka_queue_append(&entry);
            added++;
        }
    }
    fclose(file);
    return err;
}

esp_err_t aka_settings_queue_remove(const char *dir)
{
    static char path[NAME_BYTES];
    esp_err_t err = ESP_OK;
    const char *const names[] = {FILE_NAME, TEMP_NAME};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (!join(path, dir, names[i])) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (unlink(path) != 0 && errno != ENOENT) {
            err = fail("remove");
        }
    }
    return err;
}
