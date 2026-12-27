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

// Off the stack, which is small in the UI task; used only with the lock held.
static char fav_path[FILE_PATH_BYTES];
static char folder_path[FILE_PATH_BYTES];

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
    aka_browse_port_lock();
    file_path(folder_path, sizeof(folder_path), FAV_FOLDER);
    file_path(fav_path, sizeof(fav_path), FAV_FILE);
    esp_err_t err = ESP_OK;
    if (!has_locked(fav_path, path)) {
        err = mkdir(folder_path, 0755) == 0 || errno == EEXIST
                  ? aka_browse_lines_rewrite(fav_path, NULL, NULL, path)
                  : ESP_FAIL;
    }
    aka_browse_port_unlock();
    return err;
}

esp_err_t aka_browse_fav_remove(const char *path)
{
    search_t search = {.path = path};
    aka_browse_port_lock();
    file_path(fav_path, sizeof(fav_path), FAV_FILE);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (has_locked(fav_path, path)) {
        err = aka_browse_lines_rewrite(fav_path, other_line, &search, NULL);
    }
    aka_browse_port_unlock();
    return err;
}

bool aka_browse_fav_has(const char *path)
{
    aka_browse_port_lock();
    file_path(fav_path, sizeof(fav_path), FAV_FILE);
    const bool found = has_locked(fav_path, path);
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
    each_t each = {.fn = fn, .ctx = ctx};
    aka_browse_port_lock();
    file_path(fav_path, sizeof(fav_path), FAV_FILE);
    const esp_err_t err = aka_browse_lines_read(fav_path, each_line, &each);
    aka_browse_port_unlock();
    return err;
}
