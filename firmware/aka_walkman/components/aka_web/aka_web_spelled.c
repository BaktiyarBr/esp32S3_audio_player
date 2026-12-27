// The check of aka_web_store.h that a name is spelled as its folder lists it.
// Apart from the rest of the store so that its buffer can lie in PSRAM.
#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "aka_web_store.h"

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
