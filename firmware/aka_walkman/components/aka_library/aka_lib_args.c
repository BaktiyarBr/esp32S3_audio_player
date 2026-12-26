// What the arguments of the `lib` command ask for.
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "aka_lib_priv.h"

#define OFFSET_PREFIX "offset="

// A decimal number that fits 32 bits.
static bool number(const char *text, uint32_t *out)
{
    if (*text < '0' || *text > '9') {
        return false;
    }
    char *end = NULL;
    errno = 0;
    const unsigned long value = strtoul(text, &end, 10);
    if (*end != '\0' || errno != 0 || value > UINT32_MAX) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

// argv[first...] with one space between them. False if they do not fit.
static bool join(char *out, size_t out_size, int argc, char **argv, int first)
{
    size_t used = 0;
    for (int i = first; i < argc; i++) {
        const size_t length = strlen(argv[i]);
        if (used + length + 2 > out_size) {
            return false;
        }
        if (i > first) {
            out[used++] = ' ';
        }
        memcpy(out + used, argv[i], length);
        used += length;
    }
    out[used] = '\0';
    return true;
}

// The query commands. `words` is how many arguments follow the name, without
// the offset.
static bool query(aka_lib_command_t *out, const char *name, int argc, char **argv, int words)
{
    static const struct {
        const char *name;
        aka_library_query_kind_t kind;
        int fewest;
        int most;
    } queries[] = {
        {"artists", AKA_LIBRARY_ARTISTS, 0, 0},
        {"albums", AKA_LIBRARY_ALBUMS, 0, AKA_LIBRARY_PATH_BYTES},
        {"tracks", AKA_LIBRARY_TRACKS, 1, 1},
        {"genres", AKA_LIBRARY_GENRES, 0, 0},
        {"folder", AKA_LIBRARY_FOLDER, 1, AKA_LIBRARY_PATH_BYTES},
        {"search", AKA_LIBRARY_SEARCH, 1, AKA_LIBRARY_PATH_BYTES},
    };
    for (size_t i = 0; i < sizeof(queries) / sizeof(queries[0]); i++) {
        if (strcmp(name, queries[i].name) != 0) {
            continue;
        }
        out->kind = AKA_LIB_CMD_QUERY;
        out->query.kind = queries[i].kind;
        if (words < queries[i].fewest || words > queries[i].most
            || !join(out->text, sizeof(out->text), argc, argv, 2)) {
            return false;
        }
        if (queries[i].kind == AKA_LIBRARY_TRACKS) {
            return number(out->text, &out->query.album_id);
        }
        out->query.text = words > 0 ? out->text : NULL;
        return true;
    }
    return false;
}

static bool plain(aka_lib_command_t *out, const char *name)
{
    static const struct {
        const char *name;
        aka_lib_command_kind_t kind;
    } commands[] = {
        {"scan", AKA_LIB_CMD_SCAN},
        {"stats", AKA_LIB_CMD_STATS},
        {"clear", AKA_LIB_CMD_CLEAR},
    };
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (strcmp(name, commands[i].name) == 0) {
            out->kind = commands[i].kind;
            return true;
        }
    }
    return false;
}

bool aka_lib_parse_command(int argc, char **argv, aka_lib_command_t *out)
{
    memset(out, 0, sizeof(*out));
    if (argc < 2) {
        return false;
    }
    if (argc == 2 && plain(out, argv[1])) {
        return true;
    }
    const size_t prefix = strlen(OFFSET_PREFIX);
    if (argc > 2 && strncmp(argv[argc - 1], OFFSET_PREFIX, prefix) == 0) {
        if (!number(argv[argc - 1] + prefix, &out->query.offset)) {
            return false;
        }
        argc--;
    }
    return query(out, argv[1], argc, argv, argc - 2);
}
