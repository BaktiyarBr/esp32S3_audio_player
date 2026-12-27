// See spk_store.h.
#include "spk_store.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "spk_path.h"

#define LINE_BYTES (SPK_PATH_BYTES + 64)
#define NAME_BYTES 320 // of the database, under the root

spk_pos_t spk_pos_make(uint64_t size, uint32_t position_ms, uint32_t duration_ms)
{
    return (spk_pos_t){
        .size = size,
        .position_ms = position_ms,
        .duration_ms = duration_ms,
        .finished = duration_ms > 0 && (uint64_t)position_ms + SPK_FINISHED_MS >= duration_ms,
    };
}

uint32_t spk_pos_resume_ms(const spk_pos_t *pos)
{
    if (pos->finished || pos->position_ms <= SPK_RESUME_REWIND_MS) {
        return 0;
    }
    return pos->position_ms - SPK_RESUME_REWIND_MS;
}

static void names(const char *root, char *db, char *fresh)
{
    snprintf(db, NAME_BYTES, "%s/.aka/positions.db", root);
    snprintf(fresh, NAME_BYTES, "%s/.aka/positions.new", root);
}

// A power cut between removing the old file and renaming the new one leaves
// only the new one, which is complete.
static FILE *open_db(const char *db, const char *fresh)
{
    FILE *file = fopen(db, "r");
    if (file == NULL && rename(fresh, db) == 0) {
        file = fopen(db, "r");
    }
    return file;
}

// The next whole line that parses; `*path` points into `line`.
static bool next_entry(FILE *file, char *line, spk_pos_t *pos, char **path)
{
    while (fgets(line, LINE_BYTES, file) != NULL) {
        char *end = strchr(line, '\n');
        if (end == NULL) {
            continue; // cut off or too long
        }
        *end = '\0';
        int at = 0;
        unsigned finished = 0;
        if (sscanf(line, "%" SCNu64 "\t%" SCNu32 "\t%" SCNu32 "\t%u\t%n", &pos->size,
                   &pos->position_ms, &pos->duration_ms, &finished, &at)
                == 4
            && at > 0 && line[at] == '/') {
            pos->finished = finished != 0;
            *path = line + at;
            return true;
        }
    }
    return false;
}

// Calls `fn` for every entry of the open file, which may be NULL: none.
static esp_err_t each_in(FILE *file, spk_store_each_fn fn, void *ctx)
{
    char *line = malloc(LINE_BYTES);
    if (line == NULL) {
        return ESP_ERR_NO_MEM;
    }
    spk_pos_t pos;
    char *path;
    if (file != NULL) {
        rewind(file);
    }
    while (file != NULL && next_entry(file, line, &pos, &path)) {
        fn(ctx, path, &pos);
    }
    free(line);
    return file != NULL && ferror(file) ? ESP_FAIL : ESP_OK;
}

esp_err_t spk_store_each(const char *root, spk_store_each_fn fn, void *ctx)
{
    char db[NAME_BYTES];
    char fresh[NAME_BYTES];
    names(root, db, fresh);
    FILE *file = open_db(db, fresh);
    const esp_err_t err = each_in(file, fn, ctx);
    if (file != NULL) {
        fclose(file);
    }
    return err;
}

typedef struct {
    const char *path;
    uint64_t size;
    spk_pos_t *out;
    bool found;
} find_t;

static void find(void *ctx, const char *path, const spk_pos_t *pos)
{
    find_t *wanted = ctx;
    if (strcasecmp(path, wanted->path) == 0) {
        wanted->found = pos->size == wanted->size;
        *wanted->out = *pos;
    }
}

esp_err_t spk_store_get(const char *root, const char *path, uint64_t size, spk_pos_t *out)
{
    find_t wanted = {.path = path, .size = size, .out = out};
    const esp_err_t err = spk_store_each(root, find, &wanted);
    if (err != ESP_OK) {
        return err;
    }
    return wanted.found ? ESP_OK : ESP_ERR_NOT_FOUND;
}

typedef struct {
    const char *skip;
    size_t count;
    size_t drop; // of the oldest
    FILE *to;
    bool failed;
} copy_t;

static void count_other(void *ctx, const char *path, const spk_pos_t *pos)
{
    (void)pos;
    copy_t *copy = ctx;
    copy->count += strcasecmp(path, copy->skip) != 0;
}

static void write_entry(copy_t *copy, const char *path, const spk_pos_t *pos)
{
    if (fprintf(copy->to, "%" PRIu64 "\t%" PRIu32 "\t%" PRIu32 "\t%d\t%s\n", pos->size,
                pos->position_ms, pos->duration_ms, pos->finished ? 1 : 0, path)
        < 0) {
        copy->failed = true;
    }
}

static void copy_other(void *ctx, const char *path, const spk_pos_t *pos)
{
    copy_t *copy = ctx;
    if (strcasecmp(path, copy->skip) == 0) {
        return;
    }
    if (copy->drop > 0) {
        copy->drop--;
        return;
    }
    write_entry(copy, path, pos);
}

// The whole new file from the old one, on the card before it is used.
static esp_err_t write_new(FILE *old, const char *fresh, const char *path, const spk_pos_t *pos)
{
    copy_t copy = {.skip = path};
    esp_err_t err = each_in(old, count_other, &copy);
    if (err != ESP_OK) {
        return err;
    }
    copy.drop = copy.count >= SPK_STORE_MAX ? copy.count - SPK_STORE_MAX + 1 : 0;
    copy.to = fopen(fresh, "w");
    if (copy.to == NULL) {
        return ESP_FAIL;
    }
    err = each_in(old, copy_other, &copy);
    if (err == ESP_OK) {
        write_entry(&copy, path, pos);
    }
    const bool stored = fflush(copy.to) == 0 && fsync(fileno(copy.to)) == 0;
    const bool closed = fclose(copy.to) == 0;
    return err != ESP_OK ? err : stored && closed && !copy.failed ? ESP_OK : ESP_FAIL;
}

esp_err_t spk_store_put(const char *root, const char *path, const spk_pos_t *pos)
{
    if (root == NULL || path == NULL || pos == NULL || path[0] != '/'
        || strlen(path) >= SPK_PATH_BYTES || strchr(path, '\n') != NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    char db[NAME_BYTES];
    char fresh[NAME_BYTES];
    char folder[NAME_BYTES];
    names(root, db, fresh);
    snprintf(folder, sizeof(folder), "%s/.aka", root);
    (void)mkdir(folder, 0775); // there already is fine
    // Opened before the new file exists: opening recovers a lone new file.
    FILE *old = open_db(db, fresh);
    const esp_err_t err = write_new(old, fresh, path, pos);
    if (old != NULL) {
        fclose(old);
    }
    if (err != ESP_OK) {
        (void)remove(fresh);
        return err;
    }
    (void)remove(db); // FAT does not rename over a file
    return rename(fresh, db) == 0 ? ESP_OK : ESP_FAIL;
}
