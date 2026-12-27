#include "aka_web_store.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PART_NAME ".aka-upload.part"
#define OLD_NAME ".aka-replaced.part"

static atomic_bool stopping;

void aka_web_store_stop(bool stop)
{
    atomic_store(&stopping, stop);
}

static aka_web_fs_t from_errno(void)
{
    switch (errno) {
    case ENOENT:
        return AKA_WEB_FS_NOT_FOUND;
    case EEXIST:
        return AKA_WEB_FS_EXISTS;
    case ENOSPC:
        return AKA_WEB_FS_FULL;
    default:
        return AKA_WEB_FS_ERROR;
    }
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

// "<folder of path>/<name>"
static bool beside(const char *path, const char *name, char out[AKA_WEB_PATH_MAX])
{
    const int folder = (int)(base_name(path) - path);
    const int len = snprintf(out, AKA_WEB_PATH_MAX, "%.*s%s", folder, path, name);
    return len > 0 && len < AKA_WEB_PATH_MAX;
}

static bool reserved(const char *path)
{
    return strcasecmp(base_name(path), PART_NAME) == 0
           || strcasecmp(base_name(path), OLD_NAME) == 0;
}

static bool is_folder(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

static bool exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static bool parent_there(const char *path)
{
    char folder[AKA_WEB_PATH_MAX];
    const int len = (int)(base_name(path) - path) - 1;
    if (len <= 0) {
        return true;
    }
    snprintf(folder, sizeof(folder), "%.*s", len, path);
    return is_folder(folder);
}

// ---------------- delete ----------------

// Whether `name` fits behind the `len` bytes of `path`; then it is put there.
static bool step_into(char path[AKA_WEB_PATH_MAX], size_t len, const char *name)
{
    if (len + 1 + strlen(name) >= AKA_WEB_PATH_MAX) {
        return false;
    }
    path[len] = '/';
    strcpy(path + len + 1, name);
    return true;
}

static bool dots(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

static aka_web_fs_t remove_tree(char path[AKA_WEB_PATH_MAX], int depth)
{
    struct stat info;
    if (stat(path, &info) != 0) {
        return from_errno();
    }
    if (!S_ISDIR(info.st_mode)) {
        return unlink(path) == 0 ? AKA_WEB_FS_OK : from_errno();
    }
    if (depth >= AKA_WEB_TREE_DEPTH) {
        return AKA_WEB_FS_TOO_DEEP;
    }
    DIR *folder = opendir(path);
    if (folder == NULL) {
        return from_errno();
    }
    const size_t len = strlen(path);
    aka_web_fs_t result = AKA_WEB_FS_OK;
    struct dirent *entry;
    while (result == AKA_WEB_FS_OK && (entry = readdir(folder)) != NULL) {
        if (atomic_load(&stopping)) {
            result = AKA_WEB_FS_ERROR;
            break;
        }
        if (dots(entry->d_name)) {
            continue;
        }
        result = step_into(path, len, entry->d_name) ? remove_tree(path, depth + 1)
                                                     : AKA_WEB_FS_TOO_DEEP;
        path[len] = '\0';
    }
    closedir(folder);
    if (result != AKA_WEB_FS_OK) {
        return result;
    }
    return rmdir(path) == 0 ? AKA_WEB_FS_OK : from_errno();
}

static aka_web_fs_t remove_at(const char *path)
{
    char walk[AKA_WEB_PATH_MAX];
    snprintf(walk, sizeof(walk), "%s", path);
    return remove_tree(walk, 0);
}

aka_web_fs_t aka_web_fs_delete(const char *path)
{
    return aka_web_path_is_root(path) ? AKA_WEB_FS_NOT_ALLOWED : remove_at(path);
}

// ---------------- into place ----------------

// Moves `from` to `to`. What is at `to` is set aside first and removed only once
// that has worked. This also holds when both names turn out to be one file (FAT
// has short names and ignores case): then the second rename fails and the first
// is undone.
static aka_web_fs_t replace(const char *from, const char *to)
{
    if (strcasecmp(from, to) == 0 || !exists(to)) {
        return rename(from, to) == 0 ? AKA_WEB_FS_OK : from_errno();
    }
    char aside[AKA_WEB_PATH_MAX];
    if (!beside(to, OLD_NAME, aside)) {
        return AKA_WEB_FS_TOO_DEEP;
    }
    (void)remove_at(aside); // left by a power cut
    if (rename(to, aside) != 0) {
        return from_errno();
    }
    if (rename(from, to) != 0) {
        const aka_web_fs_t why = from_errno();
        return rename(aside, to) == 0 ? why : AKA_WEB_FS_ERROR;
    }
    (void)remove_at(aside); // the new one is in place whatever this says
    return AKA_WEB_FS_OK;
}

// ---------------- upload ----------------

aka_web_fs_t aka_web_upload_begin(aka_web_upload_t *upload, const char *path)
{
    upload->file = -1;
    if (aka_web_path_is_root(path) || reserved(path)) {
        return AKA_WEB_FS_NOT_ALLOWED;
    }
    if (strlen(path) >= sizeof(upload->target) || !beside(path, PART_NAME, upload->part)) {
        return AKA_WEB_FS_TOO_DEEP;
    }
    strcpy(upload->target, path);
    if (!parent_there(path)) {
        return AKA_WEB_FS_NO_PARENT;
    }
    upload->existed = exists(path);
    if (upload->existed && is_folder(path)) {
        return AKA_WEB_FS_EXISTS;
    }
    upload->file = open(upload->part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    return upload->file >= 0 ? AKA_WEB_FS_OK : from_errno();
}

static aka_web_fs_t write_all(int file, const void *data, size_t len)
{
    const char *at = data;
    while (len > 0) {
        errno = 0;
        const ssize_t done = write(file, at, len);
        if (done <= 0) {
            // FatFs says nothing but the count when the card is full.
            return done == 0 || errno == ENOSPC ? AKA_WEB_FS_FULL : AKA_WEB_FS_ERROR;
        }
        at += done;
        len -= (size_t)done;
    }
    return AKA_WEB_FS_OK;
}

aka_web_fs_t aka_web_upload_write(aka_web_upload_t *upload, const void *data, size_t len)
{
    return upload->file < 0 ? AKA_WEB_FS_ERROR : write_all(upload->file, data, len);
}

void aka_web_upload_abort(aka_web_upload_t *upload)
{
    if (upload->file >= 0) {
        (void)close(upload->file);
        upload->file = -1;
        (void)unlink(upload->part);
    }
}

aka_web_fs_t aka_web_upload_finish(aka_web_upload_t *upload, bool *created)
{
    if (upload->file < 0) {
        return AKA_WEB_FS_ERROR;
    }
    const bool closed = close(upload->file) == 0;
    upload->file = -1;
    const aka_web_fs_t result = closed ? replace(upload->part, upload->target) : from_errno();
    if (result != AKA_WEB_FS_OK) {
        (void)unlink(upload->part);
    }
    *created = !upload->existed;
    return result;
}

// ---------------- folders, move, copy ----------------

aka_web_fs_t aka_web_fs_mkdir(const char *path)
{
    if (aka_web_path_is_root(path) || exists(path)) {
        return AKA_WEB_FS_EXISTS;
    }
    if (!parent_there(path)) {
        return AKA_WEB_FS_NO_PARENT;
    }
    return mkdir(path, 0777) == 0 ? AKA_WEB_FS_OK : from_errno();
}

// What move and copy both ask before they touch anything.
static aka_web_fs_t check_pair(const char *from, const char *to, bool overwrite)
{
    // Into itself, or onto a folder that holds it.
    if (aka_web_path_is_root(from) || aka_web_path_is_root(to) || reserved(to)
        || strcmp(from, to) == 0
        || (strcasecmp(from, to) != 0
            && (aka_web_path_within(to, from) || aka_web_path_within(from, to)))) {
        return AKA_WEB_FS_NOT_ALLOWED;
    }
    if (!exists(from)) {
        return AKA_WEB_FS_NOT_FOUND;
    }
    if (!parent_there(to)) {
        return AKA_WEB_FS_NO_PARENT;
    }
    // A change of case only finds itself there.
    return !overwrite && strcasecmp(from, to) != 0 && exists(to) ? AKA_WEB_FS_EXISTS
                                                                 : AKA_WEB_FS_OK;
}

aka_web_fs_t aka_web_fs_move(const char *from, const char *to, bool overwrite, bool *created)
{
    const aka_web_fs_t checked = check_pair(from, to, overwrite);
    if (checked != AKA_WEB_FS_OK) {
        return checked;
    }
    *created = strcasecmp(from, to) == 0 || !exists(to);
    return replace(from, to);
}

typedef struct {
    char from[AKA_WEB_PATH_MAX];
    char to[AKA_WEB_PATH_MAX];
    void *buffer;
    size_t buffer_bytes;
    bool shallow;
} copy_t;

static aka_web_fs_t copy_file(copy_t *copy)
{
    const int in = open(copy->from, O_RDONLY);
    if (in < 0) {
        return from_errno();
    }
    const int out = open(copy->to, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    aka_web_fs_t result = out >= 0 ? AKA_WEB_FS_OK : from_errno();
    while (result == AKA_WEB_FS_OK) {
        if (atomic_load(&stopping)) {
            result = AKA_WEB_FS_ERROR;
            break;
        }
        const ssize_t got = read(in, copy->buffer, copy->buffer_bytes);
        if (got <= 0) {
            result = got == 0 ? AKA_WEB_FS_OK : from_errno();
            break;
        }
        result = write_all(out, copy->buffer, (size_t)got);
    }
    (void)close(in);
    if (out >= 0 && close(out) != 0 && result == AKA_WEB_FS_OK) {
        result = from_errno();
    }
    return result;
}

static aka_web_fs_t copy_tree(copy_t *copy, int depth)
{
    if (!is_folder(copy->from)) {
        return copy_file(copy);
    }
    if (depth >= AKA_WEB_TREE_DEPTH) {
        return AKA_WEB_FS_TOO_DEEP;
    }
    if (mkdir(copy->to, 0777) != 0) {
        return from_errno();
    }
    if (copy->shallow) {
        return AKA_WEB_FS_OK;
    }
    DIR *folder = opendir(copy->from);
    if (folder == NULL) {
        return from_errno();
    }
    const size_t from_len = strlen(copy->from);
    const size_t to_len = strlen(copy->to);
    aka_web_fs_t result = AKA_WEB_FS_OK;
    struct dirent *entry;
    while (result == AKA_WEB_FS_OK && (entry = readdir(folder)) != NULL) {
        if (dots(entry->d_name)) {
            continue;
        }
        result = step_into(copy->from, from_len, entry->d_name)
                         && step_into(copy->to, to_len, entry->d_name)
                     ? copy_tree(copy, depth + 1)
                     : AKA_WEB_FS_TOO_DEEP;
        copy->from[from_len] = '\0';
        copy->to[to_len] = '\0';
    }
    closedir(folder);
    return result;
}

aka_web_fs_t aka_web_fs_copy(const char *from, const char *to, bool overwrite, bool shallow,
                             bool *created, void *buffer, size_t buffer_bytes)
{
    const aka_web_fs_t checked = check_pair(from, to, overwrite);
    if (checked != AKA_WEB_FS_OK) {
        return checked;
    }
    if (strcasecmp(from, to) == 0) {
        return AKA_WEB_FS_NOT_ALLOWED; // FAT holds only one of the two
    }
    copy_t *copy = calloc(1, sizeof(*copy));
    if (copy == NULL) {
        return AKA_WEB_FS_ERROR;
    }
    copy->buffer = buffer;
    copy->buffer_bytes = buffer_bytes;
    copy->shallow = shallow;
    *created = !exists(to);
    aka_web_fs_t result = AKA_WEB_FS_TOO_DEEP;
    if (strlen(from) < sizeof(copy->from) && beside(to, PART_NAME, copy->to)) {
        strcpy(copy->from, from);
        (void)remove_at(copy->to); // left by a power cut
        result = copy_tree(copy, 0);
        if (result == AKA_WEB_FS_OK) {
            result = replace(copy->to, to);
        }
        if (result != AKA_WEB_FS_OK) {
            (void)remove_at(copy->to);
        }
    }
    free(copy);
    return result;
}

bool aka_web_store_exists(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

static bool listed(const char *folder, const char *name, size_t len)
{
    DIR *const dir = opendir(folder);
    if (dir == NULL) {
        return false;
    }
    bool found = false;
    for (const struct dirent *entry = readdir(dir); entry != NULL && !found;
         entry = readdir(dir)) {
        found = strlen(entry->d_name) == len && strncasecmp(entry->d_name, name, len) == 0;
    }
    (void)closedir(dir);
    return found;
}

bool aka_web_store_spelled(const char *root, const char *path, aka_web_exists_t exists)
{
    static char part[AKA_WEB_PATH_MAX]; // the server has one task
    const size_t top = strlen(root);
    const size_t all = strlen(path);
    if (strncmp(path, root, top) != 0 || all >= sizeof(part)) {
        return false;
    }
    size_t at = top;
    while (at < all && path[at] == '/') {
        const size_t len = strcspn(path + at + 1, "/");
        const size_t end = at + 1 + len;
        memcpy(part, path, end);
        part[end] = '\0';
        if (!exists(part)) {
            return true; // nothing lies below, so the rest is new
        }
        part[at] = '\0';
        if (!listed(part, path + at + 1, len)) {
            return false;
        }
        at = end;
    }
    return true;
}
