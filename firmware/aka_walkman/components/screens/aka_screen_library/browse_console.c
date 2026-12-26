// The `fav` and `pl` console commands. Plain C, tested on the host.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "browse_port.h"
#include "browse_store.h"

#define FAV_USAGE "usage: fav add|remove <path> | list"
#define PL_USAGE                                                                  \
    "usage: pl list|create <name>|add <name> <path>|remove <name> <index>|"       \
    "rename <old> <new>|delete <name>"

static esp_err_t report(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return ESP_OK;
    case ESP_ERR_INVALID_ARG: return aka_console_fail("bad name or path");
    case ESP_ERR_INVALID_SIZE: return aka_console_fail("path too long");
    case ESP_ERR_INVALID_STATE: return aka_console_fail("exists");
    case ESP_ERR_NOT_FOUND: return aka_console_fail("not found");
    case ESP_ERR_NO_MEM: return aka_console_fail("no memory");
    default: return aka_console_fail("card error");
    }
}

static void print_favourite(void *ctx, const char *path)
{
    (void)ctx;
    printf("fav: %s\n", path);
}

static esp_err_t cmd_fav(int argc, char **argv)
{
    const bool list = argc == 2 && strcmp(argv[1], "list") == 0;
    const bool add = argc == 3 && strcmp(argv[1], "add") == 0;
    const bool remove = argc == 3 && strcmp(argv[1], "remove") == 0;
    if (!list && !add && !remove) {
        return aka_console_fail(FAV_USAGE);
    }
    if (!aka_browse_port_card()) {
        return aka_console_fail("no card");
    }
    if (list) {
        return report(aka_browse_fav_each(print_favourite, NULL));
    }
    return report(add ? aka_browse_fav_add(argv[2]) : aka_browse_fav_remove(argv[2]));
}

static esp_err_t list_playlists(void)
{
    aka_browse_names_t names;
    const esp_err_t err = aka_browse_pl_list(&names);
    if (err != ESP_OK) {
        return report(err);
    }
    for (size_t i = 0; i < names.count; i++) {
        printf("pl: %s\n", names.names[i]);
    }
    aka_browse_names_free(&names);
    return ESP_OK;
}

static bool parse_index(const char *text, size_t *index)
{
    char *end = NULL;
    errno = 0;
    const unsigned long parsed = strtoul(text, &end, 10);
    if (text[0] < '0' || text[0] > '9' || *end != '\0' || errno != 0) {
        return false;
    }
    *index = (size_t)parsed;
    return true;
}

// The subcommands that change a playlist. argv[1] is the subcommand.
static esp_err_t change(int argc, char **argv)
{
    size_t index = 0;
    if (argc == 3 && strcmp(argv[1], "create") == 0) {
        return report(aka_browse_pl_create(argv[2]));
    }
    if (argc == 3 && strcmp(argv[1], "delete") == 0) {
        return report(aka_browse_pl_delete(argv[2]));
    }
    if (argc == 4 && strcmp(argv[1], "add") == 0) {
        return report(aka_browse_pl_add(argv[2], argv[3]));
    }
    if (argc == 4 && strcmp(argv[1], "rename") == 0) {
        return report(aka_browse_pl_rename(argv[2], argv[3]));
    }
    if (argc == 4 && strcmp(argv[1], "remove") == 0 && parse_index(argv[3], &index)) {
        return report(aka_browse_pl_remove(argv[2], index));
    }
    return aka_console_fail(PL_USAGE);
}

static esp_err_t cmd_pl(int argc, char **argv)
{
    if (argc < 2) {
        return aka_console_fail(PL_USAGE);
    }
    if (!aka_browse_port_card()) {
        return aka_console_fail("no card");
    }
    return argc == 2 && strcmp(argv[1], "list") == 0 ? list_playlists() : change(argc, argv);
}

AKA_CONSOLE_CMD(fav, "fav add|remove <path> | list: favourites", cmd_fav);
AKA_CONSOLE_CMD(pl, "pl list|create|add|remove|rename|delete: playlists", cmd_pl);
