// The list of spoken files: everything under Podcasts and Audiobooks, then the
// folders marked with ".spoken" elsewhere on the card, each with how far it was
// listened to. Plain C, tested on the host. One task scans; any may read.
#include "spk_library.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "spk_engine.h"
#include "spk_path.h"
#include "spk_port.h"
#include "spk_store.h"

#define DEPTH_MAX 8

// The same files as the music library takes.
static const char *const EXTENSIONS[] = {
    "mp3",  "flac", "wav", "wave", "aif", "aiff", "aifc", "m4a", "m4b", "mp4", "aac",
    "alac", "ogg",  "oga", "opus", "mka", "ape",  "wv",   "wma", "dsf", "dff",
};
static const char *const ROOTS[] = {"Podcasts", "Audiobooks"};

typedef struct {
    aka_spoken_item_t item;
    uint64_t size;
} found_t;

// Behind SPK_LOCK_VIEW.
static struct {
    found_t *list;
    size_t count;
    bool scanning;
} shown;

// The scanning task's own, while it scans.
typedef struct {
    found_t *list;
    size_t count;
    char path[AKA_SPOKEN_PATH_BYTES];
    spk_library_breathe_fn breathe;
} scan_t;

static bool audio(const char *name)
{
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot != NULL && i < sizeof(EXTENSIONS) / sizeof(EXTENSIONS[0]); i++) {
        if (strcasecmp(dot + 1, EXTENSIONS[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void add(scan_t *scan, const char *name)
{
    if (scan->count >= AKA_SPOKEN_ITEMS_MAX) {
        return;
    }
    found_t *found = &scan->list[scan->count];
    struct stat info;
    if (stat(scan->path, &info) != 0) {
        return;
    }
    *found = (found_t){.item = {.is_new = true}, .size = (uint64_t)info.st_size};
    const char *dot = strrchr(name, '.');
    const int stem = dot != NULL && dot != name ? (int)(dot - name) : (int)strlen(name);
    size_t n = stem < AKA_SPOKEN_NAME_BYTES ? (size_t)stem : AKA_SPOKEN_NAME_BYTES - 1;
    while (n > 0 && n < (size_t)stem && (name[n] & 0xc0) == 0x80) {
        n--; // not inside a character
    }
    memcpy(found->item.name, name, n);
    snprintf(found->item.path, sizeof(found->item.path), "%s", scan->path);
    scan->count++;
}

static bool marked(scan_t *scan, size_t length)
{
    struct stat info;
    if (length + sizeof("/" SPK_MARKER) > sizeof(scan->path)) {
        return false;
    }
    strcpy(scan->path + length, "/" SPK_MARKER);
    const bool there = stat(scan->path, &info) == 0;
    scan->path[length] = '\0';
    return there;
}

static bool is_spoken_root(const char *name)
{
    return strcasecmp(name, ROOTS[0]) == 0 || strcasecmp(name, ROOTS[1]) == 0;
}

// The folder in scan->path, `length` bytes of it. `spoken`: its files count.
static void walk(scan_t *scan, size_t length, bool spoken, int depth)
{
    DIR *folder = opendir(scan->path);
    if (folder == NULL) {
        return;
    }
    if (scan->breathe != NULL) {
        scan->breathe();
    }
    const struct dirent *entry;
    while (scan->count < AKA_SPOKEN_ITEMS_MAX && (entry = readdir(folder)) != NULL) {
        const char *name = entry->d_name;
        const size_t end = length + 1 + strlen(name);
        if (name[0] == '.' || end >= sizeof(scan->path)) {
            continue;
        }
        // The roots have been walked before.
        if (depth == 0 && is_spoken_root(name)) {
            continue;
        }
        scan->path[length] = '/';
        strcpy(scan->path + length + 1, name);
        if (entry->d_type == DT_DIR && depth < DEPTH_MAX) {
            walk(scan, end, spoken || marked(scan, end), depth + 1);
        } else if (entry->d_type == DT_REG && spoken && audio(name)) {
            add(scan, name);
        }
        scan->path[length] = '\0';
    }
    closedir(folder);
}

typedef struct {
    found_t *list;
    size_t count;
} fill_t;

static void apply(void *ctx, const char *path, const spk_pos_t *pos)
{
    const fill_t *fill = ctx;
    for (size_t i = 0; i < fill->count; i++) {
        found_t *found = &fill->list[i];
        if (strcasecmp(found->item.path, path) != 0 || found->size != pos->size) {
            continue;
        }
        found->item.is_new = false;
        uint64_t cells = pos->duration_ms > 0
                             ? (uint64_t)pos->position_ms * AKA_SPOKEN_CELLS / pos->duration_ms
                             : 0;
        cells = pos->finished || cells > AKA_SPOKEN_CELLS ? AKA_SPOKEN_CELLS : cells;
        found->item.cells = (uint8_t)cells;
    }
}

static int by_path(const void *a, const void *b)
{
    return strcasecmp(((const found_t *)a)->item.path, ((const found_t *)b)->item.path);
}

// Puts what has been found so far up for the screens.
static void publish(const scan_t *scan, const char *root, bool more)
{
    found_t *list = spk_port_alloc((scan->count + 1) * sizeof(*list));
    if (list == NULL) {
        return;
    }
    memcpy(list, scan->list, scan->count * sizeof(*list));
    qsort(list, scan->count, sizeof(*list), by_path);
    fill_t fill = {.list = list, .count = scan->count};
    (void)spk_store_each(root, apply, &fill);
    spk_port_lock(SPK_LOCK_VIEW);
    found_t *old = shown.list;
    shown.list = list;
    shown.count = scan->count;
    shown.scanning = more;
    spk_port_unlock(SPK_LOCK_VIEW);
    spk_port_free(old);
    spk_engine_bump();
}

static void set_scanning(bool scanning)
{
    spk_port_lock(SPK_LOCK_VIEW);
    shown.scanning = scanning;
    spk_port_unlock(SPK_LOCK_VIEW);
    spk_engine_bump();
}

void spk_library_scan(const char *root, spk_library_breathe_fn breathe)
{
    scan_t *scan = spk_port_alloc(sizeof(*scan));
    found_t *list = spk_port_alloc(AKA_SPOKEN_ITEMS_MAX * sizeof(*list));
    if (scan != NULL && list != NULL) {
        set_scanning(true);
        *scan = (scan_t){.list = list, .breathe = breathe};
        for (size_t i = 0; i < sizeof(ROOTS) / sizeof(ROOTS[0]); i++) {
            const int n = snprintf(scan->path, sizeof(scan->path), "%s/%s", root, ROOTS[i]);
            walk(scan, (size_t)n, true, 1);
        }
        publish(scan, root, true);
        const int n = snprintf(scan->path, sizeof(scan->path), "%s", root);
        walk(scan, (size_t)n, false, 0);
        publish(scan, root, false);
    }
    spk_port_free(list);
    spk_port_free(scan);
}

bool aka_spoken_scanning(void)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const bool scanning = shown.scanning;
    spk_port_unlock(SPK_LOCK_VIEW);
    return scanning;
}

size_t aka_spoken_items(void)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const size_t count = shown.count;
    spk_port_unlock(SPK_LOCK_VIEW);
    return count;
}

bool aka_spoken_item(size_t index, aka_spoken_item_t *out)
{
    spk_port_lock(SPK_LOCK_VIEW);
    const bool there = index < shown.count;
    if (there) {
        *out = shown.list[index].item;
    }
    spk_port_unlock(SPK_LOCK_VIEW);
    return there;
}

void aka_spoken_bar(const aka_spoken_item_t *item, char *out, size_t size)
{
    if (item->is_new) {
        snprintf(out, size, "new");
        return;
    }
    char cells[AKA_SPOKEN_CELLS + 1] = "";
    for (int i = 0; i < AKA_SPOKEN_CELLS; i++) {
        cells[i] = i < item->cells ? '#' : '-';
    }
    snprintf(out, size, "[%s]", cells);
}
