// The queue file with plain file calls, so the host tests run it unchanged. A
// new version is written beside the file and put in its place, so power lost in
// between leaves one of the two whole.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_scrobble_queue.h"
#include "esp_log.h"

#define TAG "scrobble"
#define DIR_MODE 0775

typedef struct {
    bool present;
    bool whole;    // short enough to be an entry
    bool newline;  // ended by one
} line_t;

// The next line into `out`; what does not fit of an over-long one is passed over.
static line_t read_line(FILE *file, char *out, size_t size)
{
    line_t line = {0};
    if (fgets(out, (int)size, file) == NULL) {
        return line;
    }
    line.present = true;
    size_t length = strlen(out);
    line.newline = length > 0 && out[length - 1] == '\n';
    line.whole = line.newline || length + 1 < size;
    if (!line.whole) {
        int c = 0;
        while ((c = fgetc(file)) != EOF && c != '\n') {
        }
        line.newline = c == '\n';
    }
    return line;
}

void aka_scrobble_queue_init(aka_scrobble_queue_t *queue, const char *path, char *work)
{
    *queue = (aka_scrobble_queue_t){.work = work};
    snprintf(queue->path, sizeof(queue->path), "%s", path);
    snprintf(queue->spare, sizeof(queue->spare), "%s.new", path);
}

void aka_scrobble_queue_forget(aka_scrobble_queue_t *queue)
{
    queue->loaded = false;
    queue->generation++;
}

// Makes the file's folder. False without a card to make it on.
static bool make_folder(const aka_scrobble_queue_t *queue)
{
    char folder[AKA_SCROBBLE_PATH_BYTES];
    snprintf(folder, sizeof(folder), "%s", queue->path);
    char *slash = strrchr(folder, '/');
    if (slash == NULL || slash == folder) {
        return true;
    }
    *slash = '\0';
    return mkdir(folder, DIR_MODE) == 0 || errno == EEXIST;
}

static bool exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

// The new file without the old one is complete: the old one is removed only then.
static void recover(const aka_scrobble_queue_t *queue)
{
    if (!exists(queue->spare)) {
        return;
    }
    if (exists(queue->path)) {
        remove(queue->spare);
    } else if (rename(queue->spare, queue->path) != 0) {
        ESP_LOGW(TAG, "queue not recovered errno=%d", errno);
    }
}

esp_err_t aka_scrobble_queue_load(aka_scrobble_queue_t *queue)
{
    if (queue->loaded) {
        return ESP_OK;
    }
    if (!make_folder(queue)) {
        return ESP_FAIL;
    }
    recover(queue);
    queue->count = 0;
    queue->torn = false;
    FILE *file = fopen(queue->path, "rb");
    if (file == NULL) {
        queue->loaded = errno == ENOENT;
        return queue->loaded ? ESP_OK : ESP_FAIL;
    }
    for (;;) {
        const line_t line = read_line(file, queue->work, AKA_SCROBBLE_LINE_BYTES);
        if (!line.present) {
            break;
        }
        queue->count++;
        queue->torn = !line.newline;
    }
    queue->loaded = ferror(file) == 0;
    fclose(file);
    return queue->loaded ? ESP_OK : ESP_FAIL;
}

esp_err_t aka_scrobble_queue_append(aka_scrobble_queue_t *queue, const aka_scrobble_entry_t *entry)
{
    esp_err_t err = aka_scrobble_queue_load(queue);
    if (err != ESP_OK) {
        return err;
    }
    char *const text = queue->work;
    if (!aka_scrobble_entry_write(entry, text + 1, AKA_SCROBBLE_LINE_BYTES - 2)) {
        return ESP_ERR_INVALID_ARG;
    }
    // A line that was cut off is ended first, so that this one stands alone.
    text[0] = '\n';
    const size_t length = strlen(text + 1);
    text[length + 1] = '\n';
    const char *from = queue->torn ? text : text + 1;
    const size_t bytes = length + 1 + (queue->torn ? 1 : 0);

    FILE *file = fopen(queue->path, "ab");
    if (file == NULL) {
        aka_scrobble_queue_forget(queue);
        return ESP_FAIL;
    }
    const bool written = fwrite(from, 1, bytes, file) == bytes;
    if (fclose(file) != 0 || !written) {
        aka_scrobble_queue_forget(queue); // how much is there is not known
        return ESP_FAIL;
    }
    queue->torn = false;
    queue->count++;
    return ESP_OK;
}

esp_err_t aka_scrobble_queue_read(aka_scrobble_queue_t *queue, uint32_t from,
                                  aka_scrobble_visit_fn visit, void *ctx)
{
    const esp_err_t err = aka_scrobble_queue_load(queue);
    if (err != ESP_OK) {
        return err;
    }
    FILE *file = fopen(queue->path, "rb");
    if (file == NULL) {
        return errno == ENOENT ? ESP_OK : ESP_FAIL;
    }
    for (uint32_t number = queue->dropped;; number++) {
        const line_t line = read_line(file, queue->work, AKA_SCROBBLE_LINE_BYTES);
        if (!line.present) {
            break;
        }
        aka_scrobble_entry_t entry;
        if (number >= from && line.whole && aka_scrobble_entry_read(queue->work, &entry)
            && !visit(ctx, number, &entry)) {
            break;
        }
    }
    const bool failed = ferror(file) != 0;
    fclose(file);
    return failed ? ESP_FAIL : ESP_OK;
}

// What a rewrite does with the line in `work`. False: it could not be written.
typedef struct {
    aka_scrobble_edit_fn edit; // NULL: only the drop of the oldest
    void *ctx;
    uint32_t drop_first;
} plan_t;

static bool put_line(FILE *out, const char *text)
{
    const size_t length = strlen(text);
    const bool ended = length > 0 && text[length - 1] == '\n';
    return fwrite(text, 1, length, out) == length && (ended || fputc('\n', out) != EOF);
}

static bool copy_lines(aka_scrobble_queue_t *queue, FILE *in, FILE *out, const plan_t *plan,
                       uint32_t *kept)
{
    char *const text = queue->work;
    char *const changed = queue->work + AKA_SCROBBLE_LINE_BYTES;
    for (uint32_t position = 0;; position++) {
        const line_t line = read_line(in, text, AKA_SCROBBLE_LINE_BYTES);
        if (!line.present) {
            return ferror(in) == 0;
        }
        if (position < plan->drop_first) {
            continue;
        }
        const char *keep = text;
        if (plan->edit != NULL) {
            aka_scrobble_entry_t entry;
            if (!line.whole || !aka_scrobble_entry_read(text, &entry)) {
                ESP_LOGW(TAG, "queue line dropped: not an entry");
                queue->generation++; // the lines behind it have other numbers now
                continue;
            }
            const aka_scrobble_edit_t edit = plan->edit(plan->ctx, queue->dropped + position,
                                                        &entry);
            if (edit == AKA_SCROBBLE_DROP) {
                continue;
            }
            if (edit == AKA_SCROBBLE_CHANGE) {
                if (!aka_scrobble_entry_write(&entry, changed, AKA_SCROBBLE_LINE_BYTES)) {
                    return false;
                }
                keep = changed;
            }
        }
        if (!put_line(out, keep)) {
            return false;
        }
        (*kept)++;
    }
}

static esp_err_t replace_file(aka_scrobble_queue_t *queue, const plan_t *plan)
{
    FILE *in = fopen(queue->path, "rb");
    if (in == NULL) {
        return errno == ENOENT ? ESP_OK : ESP_FAIL;
    }
    FILE *out = fopen(queue->spare, "wb");
    if (out == NULL) {
        fclose(in);
        return ESP_FAIL;
    }
    uint32_t kept = 0;
    bool good = copy_lines(queue, in, out, plan, &kept);
    fclose(in);
    good = fclose(out) == 0 && good;
    if (!good) {
        remove(queue->spare);
        return ESP_FAIL;
    }
    // FAT does not rename onto an existing file.
    if (remove(queue->path) != 0 || rename(queue->spare, queue->path) != 0) {
        aka_scrobble_queue_forget(queue); // load() sorts out what is there
        return ESP_FAIL;
    }
    queue->count = kept;
    queue->torn = false;
    return ESP_OK;
}

esp_err_t aka_scrobble_queue_trim(aka_scrobble_queue_t *queue, uint32_t max, uint32_t *gone)
{
    *gone = 0;
    esp_err_t err = aka_scrobble_queue_load(queue);
    if (err != ESP_OK || queue->count <= max) {
        return err;
    }
    const plan_t plan = {.drop_first = queue->count - max};
    err = replace_file(queue, &plan);
    if (err == ESP_OK) {
        *gone = plan.drop_first;
        queue->dropped += plan.drop_first;
        ESP_LOGW(TAG, "queue full dropped=%u", (unsigned)plan.drop_first);
    }
    return err;
}

esp_err_t aka_scrobble_queue_rewrite(aka_scrobble_queue_t *queue, aka_scrobble_edit_fn edit,
                                     void *ctx)
{
    const esp_err_t err = aka_scrobble_queue_load(queue);
    if (err != ESP_OK) {
        return err;
    }
    const plan_t plan = {.edit = edit, .ctx = ctx};
    return replace_file(queue, &plan);
}
