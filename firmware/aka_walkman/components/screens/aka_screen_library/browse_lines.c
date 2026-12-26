// Reading and rewriting small text files line by line.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "browse_port.h"
#include "browse_store.h"
#include "esp_log.h"

#define LINE_BYTES 600 // longer than any path this component writes
#define FILE_PATH_BYTES 512
#define TEMP_SUFFIX ".tmp"
#define BOM "\xEF\xBB\xBF"

static const char *TAG = "browse";

void aka_browse_copy(char *out, size_t size, const char *text)
{
    size_t length = strlen(text);
    if (length >= size) {
        length = size - 1;
        while (length > 0 && ((unsigned char)text[length] & 0xc0) == 0x80) {
            length--;
        }
    }
    memmove(out, text, length);
    out[length] = '\0';
}

static bool exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

// A ".." segment would leave the card.
static bool climbs(const char *path)
{
    for (const char *at = strstr(path, "/.."); at != NULL; at = strstr(at + 1, "/..")) {
        if (at[3] == '/' || at[3] == '\0') {
            return true;
        }
    }
    return false;
}

esp_err_t aka_browse_check_file(const char *path)
{
    const char *root = aka_browse_port_root();
    const size_t length = strlen(root);
    if (strncmp(path, root, length) != 0 || path[length] != '/' || strpbrk(path, "\r\n") != NULL
        || climbs(path)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strlen(path) >= AKA_BROWSE_PATH_BYTES) {
        return ESP_ERR_INVALID_SIZE;
    }
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

// Paths are too long for the UI task's stack, which is small. These are used
// only with the store's lock held.
static char recovery_temp[FILE_PATH_BYTES];
static char rewrite_temp[FILE_PATH_BYTES];

static bool temp_path(const char *path, char *out, size_t size)
{
    return (size_t)snprintf(out, size, "%s" TEMP_SUFFIX, path) < size;
}

void aka_browse_lines_recover(const char *path)
{
    if (!exists(path) && temp_path(path, recovery_temp, sizeof(recovery_temp))
        && exists(recovery_temp) && rename(recovery_temp, path) != 0) {
        ESP_LOGW(TAG, "recover errno=%d", errno);
    }
}

// Cuts the line end off; false if there was none, so the line goes on.
static bool trim_end(char *line)
{
    size_t length = strlen(line);
    const bool ended = length > 0 && line[length - 1] == '\n';
    while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
        line[--length] = '\0';
    }
    return ended;
}

static const char *after_bom(const char *line)
{
    return strncmp(line, BOM, strlen(BOM)) == 0 ? line + strlen(BOM) : line;
}

// One pass over `in`: each line goes to `fn`, or to `out` if `keep` wants it. A
// line too long for the buffer is not passed on, but stays in a rewrite.
static void pass(FILE *in, FILE *out, char *line, aka_browse_line_fn fn,
                 aka_browse_keep_fn keep, void *ctx)
{
    bool continued = false;
    while (fgets(line, LINE_BYTES, in) != NULL) {
        const size_t length = strlen(line);
        const bool whole =
            !continued && (length + 1 < LINE_BYTES || line[length - 1] == '\n');
        const bool ended = trim_end(line);
        continued = !ended && !whole;
        if (fn != NULL) {
            if (whole) {
                fn(ctx, after_bom(line));
            }
        } else if (!whole || keep == NULL || keep(ctx, after_bom(line))) {
            fputs(line, out);
            if (!continued) {
                fputc('\n', out);
            }
        }
    }
    // A long last line without its end: what is added must not join it.
    if (continued && out != NULL) {
        fputc('\n', out);
    }
}

esp_err_t aka_browse_lines_read(const char *path, aka_browse_line_fn fn, void *ctx)
{
    aka_browse_lines_recover(path);
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return errno == ENOENT ? ESP_OK : ESP_FAIL;
    }
    char *line = aka_browse_port_alloc(LINE_BYTES);
    if (line == NULL) {
        fclose(file);
        return ESP_ERR_NO_MEM;
    }
    pass(file, NULL, line, fn, NULL, ctx);
    const bool failed = ferror(file) != 0;
    aka_browse_port_free(line);
    fclose(file);
    return failed ? ESP_FAIL : ESP_OK;
}

// The new content of `path`, in `temp`.
static esp_err_t write_temp(const char *path, const char *temp, aka_browse_keep_fn keep,
                            void *ctx, const char *add)
{
    FILE *in = fopen(path, "r");
    if (in == NULL && errno != ENOENT) {
        return ESP_FAIL;
    }
    FILE *out = fopen(temp, "w");
    char *line = aka_browse_port_alloc(LINE_BYTES);
    const bool ready = out != NULL && line != NULL;
    bool ok = ready;
    if (ready && in != NULL) {
        pass(in, out, line, NULL, keep, ctx);
        ok = ferror(in) == 0;
    }
    if (ready && add != NULL) {
        fputs(add, out);
        fputc('\n', out);
    }
    if (out != NULL) {
        ok = ferror(out) == 0 && ok;
        ok = fclose(out) == 0 && ok;
    }
    if (in != NULL) {
        fclose(in);
    }
    aka_browse_port_free(line);
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t aka_browse_lines_rewrite(const char *path, aka_browse_keep_fn keep, void *ctx,
                                   const char *add)
{
    char *const temp = rewrite_temp;
    if (!temp_path(path, temp, sizeof(rewrite_temp))) {
        return ESP_ERR_INVALID_SIZE;
    }
    aka_browse_lines_recover(path);
    const esp_err_t err = write_temp(path, temp, keep, ctx, add);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "write errno=%d", errno);
        (void)unlink(temp); // not complete: it must never be recovered
        return err;
    }
    // FAT cannot rename over a file, so the old one goes first.
    if (unlink(path) != 0 && errno != ENOENT) {
        ESP_LOGE(TAG, "replace errno=%d", errno);
        (void)unlink(temp);
        return ESP_FAIL;
    }
    if (rename(temp, path) != 0) {
        ESP_LOGE(TAG, "rename errno=%d", errno); // the new file is the only one now
        return ESP_FAIL;
    }
    return ESP_OK;
}
