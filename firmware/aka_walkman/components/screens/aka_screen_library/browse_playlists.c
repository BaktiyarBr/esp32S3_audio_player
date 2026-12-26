// Playlists as M3U8 files.
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "browse_port.h"
#include "browse_store.h"

#define FOLDER "Playlists"
#define EXTENSION ".m3u8"
#define EXTINF "#EXTINF"
#define TEMP_SUFFIX ".tmp" // of browse_lines.c
#define FILE_PATH_BYTES 300
#define ENTRY_PATH_BYTES 600 // before "." and ".." are taken out
#define NO_LINE SIZE_MAX

static void folder_path(char *out, size_t size)
{
    snprintf(out, size, "%s/" FOLDER, aka_browse_port_root());
}

static bool name_valid(const char *name)
{
    const size_t length = strlen(name);
    if (length == 0 || length >= AKA_BROWSE_NAME_BYTES || name[0] == '.' || name[0] == ' '
        || name[length - 1] == '.' || name[length - 1] == ' ') {
        return false;
    }
    for (const char *c = name; *c != '\0'; c++) {
        if ((unsigned char)*c < 0x20 || strchr("\"*/:<>?\\|", *c) != NULL) {
            return false;
        }
    }
    return true;
}

static bool file_path(char *out, size_t size, const char *name)
{
    return name_valid(name)
           && (size_t)snprintf(out, size, "%s/" FOLDER "/%s" EXTENSION, aka_browse_port_root(),
                               name) < size;
}

static bool is_file(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

static bool is_playlist(const char *path)
{
    aka_browse_lines_recover(path);
    return is_file(path);
}

// What a cut write left behind must not bring back a playlist that is gone.
static void drop_leftover(const char *path)
{
    char temp[FILE_PATH_BYTES + sizeof(TEMP_SUFFIX)];
    snprintf(temp, sizeof(temp), "%s" TEMP_SUFFIX, path);
    (void)unlink(temp); // there is none, as a rule
}

static esp_err_t create_locked(const char *path)
{
    char folder[FILE_PATH_BYTES];
    folder_path(folder, sizeof(folder));
    if (mkdir(folder, 0755) != 0 && errno != EEXIST) {
        return ESP_FAIL;
    }
    if (is_playlist(path)) {
        return ESP_ERR_INVALID_STATE;
    }
    return aka_browse_lines_rewrite(path, NULL, NULL, NULL);
}

esp_err_t aka_browse_pl_create(const char *name)
{
    char path[FILE_PATH_BYTES];
    if (!file_path(path, sizeof(path), name)) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_browse_port_lock();
    const esp_err_t err = create_locked(path);
    aka_browse_port_unlock();
    return err;
}

// What a playlist says of `path`, a file on the card: relative to the folder of
// the playlists.
static void relative(const char *path, char *out, size_t size)
{
    const char *below = path + strlen(aka_browse_port_root()) + 1;
    const size_t folder = strlen(FOLDER "/");
    if (strncasecmp(below, FOLDER "/", folder) == 0) {
        below += folder;
        // A line that starts with '#' is a comment.
        snprintf(out, size, "%s%s", below[0] == '#' ? "./" : "", below);
    } else {
        snprintf(out, size, "../%s", below);
    }
}

esp_err_t aka_browse_pl_add(const char *name, const char *path)
{
    char list[FILE_PATH_BYTES];
    char entry[AKA_BROWSE_PATH_BYTES + 4];
    if (!file_path(list, sizeof(list), name)) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_err_t valid = aka_browse_check_file(path);
    if (valid != ESP_OK) {
        return valid;
    }
    relative(path, entry, sizeof(entry));
    aka_browse_port_lock();
    const esp_err_t err = is_playlist(list) ? aka_browse_lines_rewrite(list, NULL, NULL, entry)
                                        : ESP_ERR_NOT_FOUND;
    aka_browse_port_unlock();
    return err;
}

static bool is_entry(const char *line)
{
    while (isspace((unsigned char)*line)) {
        line++;
    }
    return *line != '\0' && *line != '#';
}

// ---- removing ----

typedef struct {
    size_t wanted; // entry
    size_t entries;
    size_t line;
    size_t info; // the #EXTINF line waiting for its entry
    size_t drop_entry;
    size_t drop_info;
} removal_t;

static void find_entry(void *ctx, const char *line)
{
    removal_t *removal = ctx;
    if (strncmp(line, EXTINF, strlen(EXTINF)) == 0) {
        removal->info = removal->line;
    } else if (is_entry(line)) {
        if (removal->entries == removal->wanted) {
            removal->drop_entry = removal->line;
            removal->drop_info = removal->info;
        }
        removal->entries++;
        removal->info = NO_LINE;
    }
    removal->line++;
}

static bool keep_others(void *ctx, const char *line)
{
    (void)line;
    removal_t *removal = ctx;
    const size_t at = removal->line++;
    return at != removal->drop_entry && at != removal->drop_info;
}

static esp_err_t remove_locked(const char *list, size_t index)
{
    removal_t removal = {
        .wanted = index, .info = NO_LINE, .drop_entry = NO_LINE, .drop_info = NO_LINE};
    const esp_err_t err = aka_browse_lines_read(list, find_entry, &removal);
    if (err != ESP_OK) {
        return err;
    }
    if (removal.drop_entry == NO_LINE) {
        return ESP_ERR_NOT_FOUND;
    }
    removal.line = 0;
    return aka_browse_lines_rewrite(list, keep_others, &removal, NULL);
}

esp_err_t aka_browse_pl_remove(const char *name, size_t index)
{
    char list[FILE_PATH_BYTES];
    if (!file_path(list, sizeof(list), name)) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_browse_port_lock();
    const esp_err_t err = is_playlist(list) ? remove_locked(list, index) : ESP_ERR_NOT_FOUND;
    aka_browse_port_unlock();
    return err;
}

// ---- renaming and deleting ----

static esp_err_t rename_locked(const char *from, const char *to, bool same_file)
{
    if (!is_playlist(from)) {
        return ESP_ERR_NOT_FOUND;
    }
    if (!same_file && is_playlist(to)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (rename(from, to) != 0) {
        return ESP_FAIL;
    }
    drop_leftover(from);
    return ESP_OK;
}

esp_err_t aka_browse_pl_rename(const char *from, const char *to)
{
    char old_path[FILE_PATH_BYTES];
    char new_path[FILE_PATH_BYTES];
    if (!file_path(old_path, sizeof(old_path), from)
        || !file_path(new_path, sizeof(new_path), to)) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_browse_port_lock();
    const esp_err_t err = rename_locked(old_path, new_path, strcasecmp(from, to) == 0);
    aka_browse_port_unlock();
    return err;
}

esp_err_t aka_browse_pl_delete(const char *name)
{
    char path[FILE_PATH_BYTES];
    if (!file_path(path, sizeof(path), name)) {
        return ESP_ERR_INVALID_ARG;
    }
    aka_browse_port_lock();
    esp_err_t err = ESP_OK;
    aka_browse_lines_recover(path);
    if (unlink(path) != 0) {
        err = errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    } else {
        drop_leftover(path);
    }
    aka_browse_port_unlock();
    return err;
}

// ---- reading ----

// Removes "." and ".." segments of an absolute path, in place.
static void normalise(char *path)
{
    char *out = path + 1;
    const char *in = path + 1;
    while (*in != '\0') {
        const size_t length = strcspn(in, "/");
        const bool more = in[length] == '/';
        if (length == 2 && in[0] == '.' && in[1] == '.' && out > path + 1) {
            out--; // the '/' behind the previous segment
            while (out > path + 1 && out[-1] != '/') {
                out--;
            }
        } else if (length > 0 && !(length == 1 && in[0] == '.')) {
            memmove(out, in, length);
            out += length;
            if (more) {
                *out++ = '/';
            }
        }
        in += length + (more ? 1 : 0);
    }
    *out = '\0';
}

// The absolute path that a line names. A playlist written on a computer may use
// '\' and may mean the root of the card with a leading '/'.
static void resolve(const char *line, char *out, size_t size)
{
    while (isspace((unsigned char)*line)) {
        line++;
    }
    const char *root = aka_browse_port_root();
    const size_t length = strlen(root);
    const bool absolute = line[0] == '/' || line[0] == '\\';
    if (!absolute) {
        snprintf(out, size, "%s/" FOLDER "/%s", root, line);
    } else if (strncmp(line, root, length) == 0 && line[length] == '/') {
        snprintf(out, size, "%s", line);
    } else {
        snprintf(out, size, "%s%s", root, line);
    }
    for (char *c = out; *c != '\0'; c++) {
        *c = *c == '\\' ? '/' : *c;
    }
    size_t end = strlen(out);
    while (end > 0 && isspace((unsigned char)out[end - 1])) {
        out[--end] = '\0';
    }
    normalise(out);
}

typedef struct {
    aka_browse_line_fn fn;
    void *ctx;
    char path[ENTRY_PATH_BYTES];
} entries_t;

static void each_entry(void *ctx, const char *line)
{
    entries_t *entries = ctx;
    if (is_entry(line)) {
        resolve(line, entries->path, sizeof(entries->path));
        entries->fn(entries->ctx, entries->path);
    }
}

esp_err_t aka_browse_pl_each(const char *name, aka_browse_line_fn fn, void *ctx)
{
    char list[FILE_PATH_BYTES];
    if (!file_path(list, sizeof(list), name)) {
        return ESP_ERR_INVALID_ARG;
    }
    entries_t *entries = aka_browse_port_alloc(sizeof(*entries));
    if (entries == NULL) {
        return ESP_ERR_NO_MEM;
    }
    entries->fn = fn;
    entries->ctx = ctx;
    aka_browse_port_lock();
    const esp_err_t err =
        is_playlist(list) ? aka_browse_lines_read(list, each_entry, entries) : ESP_ERR_NOT_FOUND;
    aka_browse_port_unlock();
    aka_browse_port_free(entries);
    return err;
}

void aka_browse_pl_default_name(char *out, size_t size)
{
    char path[FILE_PATH_BYTES];
    // Looking for one may finish a cut rename, so it needs the lock. The limit
    // is only there to end the loop if the card answers oddly.
    aka_browse_port_lock();
    bool taken = true;
    for (int n = 1; taken && n <= AKA_BROWSE_PLAYLISTS_MAX + 1; n++) {
        snprintf(out, size, "Playlist %d", n);
        taken = file_path(path, sizeof(path), out) && is_playlist(path);
    }
    aka_browse_port_unlock();
}

static bool ends_in(const char *text, size_t length, const char *end)
{
    const size_t n = strlen(end);
    return length > n && strncasecmp(text + length - n, end, n) == 0;
}

// Adds the playlist that the file name `file` is, if it is one. So is one that
// a cut rename left as "<name>.m3u8.tmp" only; opening it finishes the rename.
static void take_name(aka_browse_names_t *names, const char *file)
{
    size_t length = strlen(file);
    const bool cut = ends_in(file, length, EXTENSION TEMP_SUFFIX);
    length -= cut ? strlen(TEMP_SUFFIX) : 0;
    if (names->count >= AKA_BROWSE_PLAYLISTS_MAX || file[0] == '.'
        || !ends_in(file, length, EXTENSION)
        || length - strlen(EXTENSION) >= AKA_BROWSE_NAME_BYTES) {
        return;
    }
    length -= strlen(EXTENSION);
    char *name = names->names[names->count];
    memcpy(name, file, length);
    name[length] = '\0';
    char path[FILE_PATH_BYTES];
    if (!cut || (file_path(path, sizeof(path), name) && !is_file(path))) {
        names->count++;
    }
}

static int compare_names(const void *a, const void *b)
{
    return strcasecmp(a, b);
}

esp_err_t aka_browse_pl_list(aka_browse_names_t *out)
{
    *out = (aka_browse_names_t){0};
    out->names = aka_browse_port_alloc(AKA_BROWSE_PLAYLISTS_MAX * sizeof(*out->names));
    if (out->names == NULL) {
        return ESP_ERR_NO_MEM;
    }
    char folder[FILE_PATH_BYTES];
    folder_path(folder, sizeof(folder));
    aka_browse_port_lock();
    DIR *dir = opendir(folder);
    // No folder yet: no playlists.
    for (const struct dirent *entry = dir != NULL ? readdir(dir) : NULL; entry != NULL;
         entry = readdir(dir)) {
        take_name(out, entry->d_name);
    }
    if (dir != NULL) {
        closedir(dir);
    }
    aka_browse_port_unlock();
    qsort(out->names, out->count, sizeof(*out->names), compare_names);
    return ESP_OK;
}

void aka_browse_names_free(aka_browse_names_t *names)
{
    aka_browse_port_free(names->names);
    *names = (aka_browse_names_t){0};
}
