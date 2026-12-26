// The `lib` console command.
#include <inttypes.h>
#include <stdio.h>

#include "aka_console.h"
#include "aka_lib_priv.h"

#define USAGE \
    "usage: lib scan|artists|albums [artist]|tracks <album-id>|genres|folder <path>|" \
    "search <text>|stats|clear [offset=<n>]"

static void print_item(const aka_library_item_t *item)
{
    switch (item->kind) {
    case AKA_LIBRARY_ITEM_ARTIST:
        printf("artist: %s (tracks=%" PRIu32 ")\n", item->name, item->tracks);
        break;
    case AKA_LIBRARY_ITEM_ALBUM:
        printf("album: id=%" PRIu32 " %s - %s (tracks=%" PRIu32 ")\n", item->id, item->name,
               item->artist, item->tracks);
        break;
    case AKA_LIBRARY_ITEM_GENRE:
        printf("genre: %s (tracks=%" PRIu32 ")\n", item->name, item->tracks);
        break;
    case AKA_LIBRARY_ITEM_FOLDER:
        printf("folder: %s (tracks=%" PRIu32 ")\n", item->path, item->tracks);
        break;
    case AKA_LIBRARY_ITEM_TRACK:
        printf("track: %u.%02u %s - %s - %s | %s\n", item->disc, item->track, item->name,
               item->artist, item->album, item->path);
        break;
    }
}

static esp_err_t fail(esp_err_t err, const aka_library_query_t *query)
{
    switch (err) {
    case ESP_ERR_INVALID_STATE: return aka_console_fail("no index");
    case ESP_ERR_NOT_FOUND:
        return aka_console_fail(query->kind == AKA_LIBRARY_TRACKS ? "no such album"
                                                                  : "no such folder");
    case ESP_ERR_NO_MEM: return aka_console_fail("no memory");
    default: return aka_console_fail("%s", esp_err_to_name(err));
    }
}

static esp_err_t run_query(const aka_library_query_t *query)
{
    aka_library_item_t *items = aka_lib_alloc(AKA_LIBRARY_PAGE * sizeof(*items));
    if (items == NULL) {
        return aka_console_fail("no memory");
    }
    aka_library_result_t result = {0};
    const esp_err_t err = aka_library_query(query, items, AKA_LIBRARY_PAGE, &result);
    if (err == ESP_OK) {
        for (size_t i = 0; i < result.count; i++) {
            print_item(&items[i]);
        }
        printf("total: %u\n", (unsigned)result.total);
    }
    aka_lib_free(items);
    return err == ESP_OK ? ESP_OK : fail(err, query);
}

// Scans in the background and waits for it, so that the next line sees the
// result.
static esp_err_t run_scan(void)
{
    esp_err_t err = aka_library_scan_start();
    if (err == ESP_ERR_NOT_FOUND) {
        return aka_console_fail("no card");
    }
    if (err == ESP_OK) {
        err = aka_library_scan_wait();
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return aka_console_fail("scan aborted");
    }
    return err == ESP_OK ? ESP_OK : aka_console_fail("scan failed: %s", esp_err_to_name(err));
}

static esp_err_t run_stats(void)
{
    aka_library_stats_t stats;
    const esp_err_t err = aka_library_get_stats(&stats);
    if (err != ESP_OK) {
        return err;
    }
    printf("stats: loaded=%d scanning=%d tracks=%" PRIu32 " albums=%" PRIu32 " artists=%" PRIu32
           " genres=%" PRIu32 " folders=%" PRIu32 " psram_bytes=%u\n",
           stats.loaded, stats.scanning, stats.tracks, stats.albums, stats.artists,
           stats.genres, stats.folders, (unsigned)stats.memory_bytes);
    return ESP_OK;
}

static esp_err_t cmd_lib(int argc, char **argv)
{
    // Not on the stack; commands run one at a time.
    static aka_lib_command_t command;
    if (!aka_lib_parse_command(argc, argv, &command)) {
        return aka_console_fail(USAGE);
    }
    switch (command.kind) {
    case AKA_LIB_CMD_QUERY:
        return run_query(&command.query);
    case AKA_LIB_CMD_SCAN:
        return run_scan();
    case AKA_LIB_CMD_STATS:
        return run_stats();
    case AKA_LIB_CMD_CLEAR:
        return aka_library_clear() == ESP_OK ? ESP_OK
                                             : aka_console_fail("cannot delete the index");
    }
    return aka_console_fail(USAGE);
}

AKA_CONSOLE_CMD(lib, "lib scan|artists|albums|tracks|genres|folder|search|stats|clear", cmd_lib);
