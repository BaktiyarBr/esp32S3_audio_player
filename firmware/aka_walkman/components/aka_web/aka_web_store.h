// What the file API and WebDAV do to the card. Plain C over POSIX calls, tested
// on the host. Paths are made by aka_web_path_make() (or lie below a test
// folder); who may call, and what is playing, is checked before.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aka_web_path.h"

#define AKA_WEB_TREE_DEPTH 16 // folders inside folders that delete and copy take

typedef enum {
    AKA_WEB_FS_OK,
    AKA_WEB_FS_NOT_FOUND,
    AKA_WEB_FS_EXISTS,
    AKA_WEB_FS_NO_PARENT,   // the folder it should go into is not there
    AKA_WEB_FS_NOT_ALLOWED, // the card itself, or into itself
    AKA_WEB_FS_FULL,
    AKA_WEB_FS_TOO_DEEP,    // or a path that gets too long
    AKA_WEB_FS_ERROR,       // the card
} aka_web_fs_t;

// A file on its way in. It is written beside its place and moved there when it
// is complete, so that a broken transfer leaves neither a partial file nor a
// damaged old one. One at a time per folder.
typedef struct {
    int file; // -1: none
    bool existed;
    char target[AKA_WEB_PATH_MAX];
    char part[AKA_WEB_PATH_MAX];
} aka_web_upload_t;

// AKA_WEB_FS_EXISTS if `path` is a folder.
aka_web_fs_t aka_web_upload_begin(aka_web_upload_t *upload, const char *path);
aka_web_fs_t aka_web_upload_write(aka_web_upload_t *upload, const void *data, size_t len);
// Moves the file into place; on an error nothing is left of it. `created`: there
// was no file of that name before.
aka_web_fs_t aka_web_upload_finish(aka_web_upload_t *upload, bool *created);
// Removes what has arrived. Also for an upload that never began.
void aka_web_upload_abort(aka_web_upload_t *upload);

// While set, a delete or copy under way gives up with AKA_WEB_FS_ERROR: the
// server is being stopped. From any task.
void aka_web_store_stop(bool stop);

// A file, or a folder with all that is in it.
aka_web_fs_t aka_web_fs_delete(const char *path);
aka_web_fs_t aka_web_fs_mkdir(const char *path);
// Renames a file or folder. An existing `to` is replaced only with `overwrite`,
// and only once the move has worked. `created`: there was nothing at `to`.
aka_web_fs_t aka_web_fs_move(const char *from, const char *to, bool overwrite, bool *created);
// The same, keeping `from`. `buffer` carries the bytes; `shallow` copies a
// folder without what is in it.
aka_web_fs_t aka_web_fs_copy(const char *from, const char *to, bool overwrite, bool shallow,
                             bool *created, void *buffer, size_t buffer_bytes);

// FAT opens a file under more names than the folder lists: the short one
// ("~1.AKA" for ".aka") and other cases of non-ASCII letters. Every part of
// `path` below `root` that exists has to be spelled as listed (ASCII case aside),
// or rules about names could be walked round. `exists` is stat() but in tests.
typedef bool (*aka_web_exists_t)(const char *path);
bool aka_web_store_spelled(const char *root, const char *path, aka_web_exists_t exists);
bool aka_web_store_exists(const char *path);
