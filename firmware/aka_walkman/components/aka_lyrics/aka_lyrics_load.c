// Where the lyrics of an audio file come from, the preferred source first:
// embedded SYLT, embedded USLT, "<name>.lrc" in the same folder. Plain C, tested
// on the host.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_lyrics_priv.h"
#include "aka_queue.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#define PATH_BYTES (AKA_QUEUE_PATH_MAX + AKA_LYRICS_PATH_EXTRA)
// Of one read: the card is free for the player between two of them.
#define READ_BYTES 4096

// `audio` with its extension, if it has one, replaced by ".lrc". False if that
// does not fit.
static bool lrc_path(const char *audio, char *out, size_t size)
{
    const char *slash = strrchr(audio, '/');
    const char *name = slash != NULL ? slash + 1 : audio;
    const char *dot = strrchr(name, '.');
    const size_t stem = dot != NULL && dot != name ? (size_t)(dot - audio) : strlen(audio);
    return (size_t)snprintf(out, size, "%.*s.lrc", (int)stem, audio) < size;
}

// As much of the file as is taken of one; returns the bytes read.
static size_t read_start(int fd, uint8_t *data, size_t size)
{
    size_t total = 0;
    while (total < size) {
        const size_t left = size - total;
        const ssize_t got = read(fd, data + total, left < READ_BYTES ? left : READ_BYTES);
        if (got < 0) {
            ESP_LOGW(AKA_LYRICS_TAG, "read errno=%d", errno);
        }
        if (got <= 0) {
            break;
        }
        total += (size_t)got;
    }
    return total;
}

static esp_err_t load_lrc(const char *path, aka_lyrics_t *out)
{
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (errno != ENOENT) {
            ESP_LOGW(AKA_LYRICS_TAG, "open errno=%d", errno);
        }
        return ESP_OK;
    }
    struct stat info;
    esp_err_t err = ESP_OK;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0) {
        const bool cut = info.st_size > AKA_LYRICS_FILE_BYTES_MAX;
        const size_t size = cut ? AKA_LYRICS_FILE_BYTES_MAX : (size_t)info.st_size;
        uint8_t *data = aka_lyrics_alloc(size);
        if (data == NULL) {
            err = ESP_ERR_NO_MEM;
        } else {
            if (cut) {
                ESP_LOGW(AKA_LYRICS_TAG, "lrc file too long, cut");
            }
            err = aka_lyrics_parse_lrc(data, read_start(fd, data, size), out);
            heap_caps_free(data);
        }
    }
    if (close(fd) != 0) {
        ESP_LOGW(AKA_LYRICS_TAG, "close errno=%d", errno);
    }
    return err;
}

esp_err_t aka_lyrics_load(const char *path, aka_lyrics_t *out)
{
    if (path == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = aka_lyrics_id3_load(path, out);
    if (err == ESP_OK && out->count == 0) {
        char beside[PATH_BYTES];
        if (lrc_path(path, beside, sizeof(beside))) {
            err = load_lrc(beside, out);
        }
    }
    if (err == ESP_OK && out->count > 0 && !out->synced) {
        err = aka_lyrics_wrap(out);
    }
    if (err != ESP_OK) {
        aka_lyrics_free(out);
    }
    return err;
}
