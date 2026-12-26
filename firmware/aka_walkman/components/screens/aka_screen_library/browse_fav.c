// The favourites file.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "browse_port.h"
#include "browse_store.h"

#define FAV_FOLDER ".aka"
#define FAV_FILE FAV_FOLDER "/fav.txt"
#define FILE_PATH_BYTES 300

typedef struct {
    const char *path;
    bool found;
} search_t;

static void file_path(char *out, size_t size, const char *name)
{
    snprintf(out, size, "%s/%s", aka_browse_port_root(), name);
}

// FAT ignores case, so two spellings are one file.
static void find_line(void *ctx, const char *line)
{
    search_t *search = ctx;
    search->found = search->found || strcasecmp(line, search->path) == 0;
}

static bool other_line(void *ctx, const char *line)
{
    search_t *search = ctx;
    const bool same = strcasecmp(line, search->path) == 0;
    search->found = search->found || same;
    return !same;
}

static bool has_locked(const char *fav, const char *path)
{
    search_t search = {.path = path};
    return aka_browse_lines_read(fav, find_line, &search) == ESP_OK && search.found;
}

esp_err_t aka_browse_fav_add(const char *path)
{
    const esp_err_t valid = aka_browse_check_file(path);
    if (valid != ESP_OK) {
        return valid;
    }
    char folder[FILE_PATH_BYTES];
    char fav[FILE_PATH_BYTES];
    file_path(folder, sizeof(folder), FAV_FOLDER);
    file_path(fav, sizeof(fav), FAV_FILE);
    aka_browse_port_lock();
    esp_err_t err = ESP_OK;
    if (!has_locked(fav, path)) {
        err = mkdir(folder, 0755) == 0 || errno == EEXIST
                  ? aka_browse_lines_rewrite(fav, NULL, NULL, path)
                  : ESP_FAIL;
    }
    aka_browse_port_unlock();
    return err;
}

esp_err_t aka_browse_fav_remove(const char *path)
{
    char fav[FILE_PATH_BYTES];
    file_path(fav, sizeof(fav), FAV_FILE);
    search_t search = {.path = path};
    aka_browse_port_lock();
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (has_locked(fav, path)) {
        err = aka_browse_lines_rewrite(fav, other_line, &search, NULL);
    }
    aka_browse_port_unlock();
    return err;
}

bool aka_browse_fav_has(const char *path)
{
    char fav[FILE_PATH_BYTES];
    file_path(fav, sizeof(fav), FAV_FILE);
    aka_browse_port_lock();
    const bool found = has_locked(fav, path);
    aka_browse_port_unlock();
    return found;
}

typedef struct {
    aka_browse_line_fn fn;
    void *ctx;
} each_t;

static void each_line(void *ctx, const char *line)
{
    const each_t *each = ctx;
    if (line[0] != '\0') {
        each->fn(each->ctx, line);
    }
}

esp_err_t aka_browse_fav_each(aka_browse_line_fn fn, void *ctx)
{
    char fav[FILE_PATH_BYTES];
    file_path(fav, sizeof(fav), FAV_FILE);
    each_t each = {.fn = fn, .ctx = ctx};
    aka_browse_port_lock();
    const esp_err_t err = aka_browse_lines_read(fav, each_line, &each);
    aka_browse_port_unlock();
    return err;
}
