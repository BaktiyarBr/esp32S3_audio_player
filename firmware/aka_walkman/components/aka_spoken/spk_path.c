// See spk_path.h.
#include "spk_path.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static const char *const ROOTS[] = {"Podcasts", "Audiobooks"};

// The part of `path` below `root`, or NULL if it is not below it.
static const char *below(const char *root, const char *path)
{
    const size_t n = strlen(root);
    return strncasecmp(path, root, n) == 0 && path[n] == '/' ? path + n + 1 : NULL;
}

bool spk_path_in_spoken_root(const char *root, const char *path)
{
    const char *rest = below(root, path);
    for (size_t i = 0; rest != NULL && i < sizeof(ROOTS) / sizeof(ROOTS[0]); i++) {
        if (below(ROOTS[i], rest) != NULL) {
            return true;
        }
    }
    return false;
}

static bool has_marker(const char *folder, size_t length)
{
    char marker[SPK_PATH_BYTES + sizeof(SPK_MARKER)];
    struct stat info;
    snprintf(marker, sizeof(marker), "%.*s/%s", (int)length, folder, SPK_MARKER);
    return stat(marker, &info) == 0;
}

bool spk_path_spoken(const char *root, const char *path)
{
    if (root == NULL || path == NULL || below(root, path) == NULL
        || strlen(path) >= SPK_PATH_BYTES) {
        return false;
    }
    if (spk_path_in_spoken_root(root, path)) {
        return true;
    }
    const size_t least = strlen(root);
    for (size_t at = strlen(path) - 1; at >= least && at > 0; at--) {
        if (path[at] == '/' && has_marker(path, at)) {
            return true;
        }
    }
    return false;
}
