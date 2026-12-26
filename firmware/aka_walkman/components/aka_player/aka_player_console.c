// The transport, queue, playlist and session console commands.
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "aka_codec.h"
#include "aka_console.h"
#include "aka_player_port.h"

#define QUEUE_USAGE "usage: queue add <path> | clear | list | remove <index>"

static esp_err_t fail(esp_err_t err)
{
    switch (err) {
    case ESP_OK: return ESP_OK;
    case ESP_ERR_INVALID_STATE: return aka_console_fail("not playing");
    case ESP_ERR_NOT_ALLOWED: return aka_console_fail("audio is busy");
    default: return aka_console_fail("%s", aka_codec_err_name(err));
    }
}

static bool parse_number(const char *text, uint32_t *value)
{
    char *end = NULL;
    errno = 0;
    const unsigned long parsed = strtoul(text, &end, 10);
    if (text[0] < '0' || text[0] > '9' || *end != '\0' || errno != 0 || parsed > UINT32_MAX) {
        return false;
    }
    *value = (uint32_t)parsed;
    return true;
}

static esp_err_t cmd_play(int argc, char **argv)
{
    if (argc != 2) {
        return aka_console_fail("usage: play <path>");
    }
    return fail(aka_player_play(argv[1]));
}

// The transport commands that take nothing.
static esp_err_t plain(int argc, esp_err_t (*call)(void))
{
    return argc == 1 ? fail(call()) : aka_console_fail("takes no arguments");
}

static esp_err_t cmd_pause(int argc, char **argv)
{
    (void)argv;
    return plain(argc, aka_player_pause);
}

static esp_err_t cmd_resume(int argc, char **argv)
{
    (void)argv;
    return plain(argc, aka_player_resume);
}

static esp_err_t cmd_stop(int argc, char **argv)
{
    (void)argv;
    return plain(argc, aka_player_stop);
}

static esp_err_t cmd_next(int argc, char **argv)
{
    (void)argv;
    return plain(argc, aka_player_next);
}

static esp_err_t cmd_prev(int argc, char **argv)
{
    (void)argv;
    return plain(argc, aka_player_prev);
}

static esp_err_t cmd_play_queue(int argc, char **argv)
{
    (void)argv;
    return plain(argc, aka_player_play_queue);
}

static esp_err_t cmd_seek(int argc, char **argv)
{
    uint32_t ms = 0;
    if (argc != 2 || !parse_number(argv[1], &ms)) {
        return aka_console_fail("usage: seek <ms>");
    }
    return fail(aka_player_seek(ms));
}

static esp_err_t queue_add(const char *path)
{
    aka_queue_entry_t entry = {0};
    struct stat info;
    if (strlen(path) >= sizeof(entry.path)) {
        return aka_console_fail("path too long");
    }
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode)) {
        return aka_console_fail("not found");
    }
    snprintf(entry.path, sizeof(entry.path), "%s", path);
    return fail(aka_queue_append(&entry));
}

static esp_err_t queue_list(void)
{
    aka_queue_entry_t entry;
    char name[AKA_QUEUE_PATH_MAX + 8];
    for (size_t i = 0; aka_queue_get(i, &entry) == ESP_OK; i++) {
        aka_queue_label(&entry, name, sizeof(name));
        printf("queue: %u %s\n", (unsigned)i, name);
    }
    return ESP_OK;
}

static esp_err_t cmd_queue(int argc, char **argv)
{
    uint32_t index = 0;
    if (argc == 3 && strcmp(argv[1], "add") == 0) {
        return queue_add(argv[2]);
    }
    if (argc == 2 && strcmp(argv[1], "clear") == 0) {
        aka_queue_clear();
        return ESP_OK;
    }
    if (argc == 2 && strcmp(argv[1], "list") == 0) {
        return queue_list();
    }
    if (argc == 3 && strcmp(argv[1], "remove") == 0 && parse_number(argv[2], &index)) {
        return fail(aka_queue_remove(index));
    }
    return aka_console_fail(QUEUE_USAGE);
}

static esp_err_t cmd_shuffle(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
        return aka_console_fail("usage: shuffle on|off");
    }
    aka_queue_set_shuffle(strcmp(argv[1], "on") == 0, aka_player_port_random());
    return ESP_OK;
}

static esp_err_t cmd_gapless(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0)) {
        return aka_console_fail("usage: gapless on|off");
    }
    return fail(aka_player_set_gapless(strcmp(argv[1], "on") == 0));
}

static esp_err_t cmd_repeat(int argc, char **argv)
{
    static const char *const names[] = {
        [AKA_REPEAT_OFF] = "off", [AKA_REPEAT_ONE] = "one", [AKA_REPEAT_ALL] = "all"};
    for (size_t i = 0; argc == 2 && i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(argv[1], names[i]) == 0) {
            aka_queue_set_repeat((aka_repeat_t)i);
            return ESP_OK;
        }
    }
    return aka_console_fail("usage: repeat off|one|all");
}

static esp_err_t cmd_playlist(int argc, char **argv)
{
    if (argc != 3 || strcmp(argv[1], "load") != 0) {
        return aka_console_fail("usage: playlist load <path>");
    }
    aka_player_playlist_result_t result;
    const esp_err_t err = aka_player_playlist_load(argv[2], aka_queue_append, &result);
    printf("playlist: added=%u missing=%u\n", (unsigned)result.added, (unsigned)result.missing);
    return fail(err);
}

static esp_err_t cmd_session(int argc, char **argv)
{
    (void)argv;
    static const char *const states[] = {[AKA_SESSION_STOPPED] = "stopped",
                                         [AKA_SESSION_PLAYING] = "playing",
                                         [AKA_SESSION_PAUSED] = "paused"};
    aka_session_info_t info;
    if (argc != 1 || aka_session_info(&info) != ESP_OK) {
        return aka_console_fail("usage: session");
    }
    printf("session: src=%s title=%s state=%s pos_ms=%" PRIu32 "\n", info.source, info.title,
           states[info.state <= AKA_SESSION_PAUSED ? info.state : AKA_SESSION_STOPPED],
           info.position_ms);
    return ESP_OK;
}

AKA_CONSOLE_CMD(play, "play <path>: play a file", cmd_play);
AKA_CONSOLE_CMD(pause, "pause playback", cmd_pause);
AKA_CONSOLE_CMD(resume, "resume playback", cmd_resume);
AKA_CONSOLE_CMD(stop, "stop playback", cmd_stop);
AKA_CONSOLE_CMD(next, "next track of the queue", cmd_next);
AKA_CONSOLE_CMD(prev, "restart the track, or the one before", cmd_prev);
AKA_CONSOLE_CMD(seek, "seek <ms>: move within the track", cmd_seek);
AKA_CONSOLE_CMD(queue, "queue add <path> | clear | list | remove <index>", cmd_queue);
AKA_CONSOLE_CMD(shuffle, "shuffle on|off: order of the queue", cmd_shuffle);
AKA_CONSOLE_CMD(repeat, "repeat off|one|all", cmd_repeat);
AKA_CONSOLE_CMD(gapless, "gapless on|off: join the tracks of the queue", cmd_gapless);
AKA_CONSOLE_CMD(playlist, "playlist load <path>: add an M3U, PLS or CUE file", cmd_playlist);
AKA_CONSOLE_CMD(session, "session: what the active source plays", cmd_session);

// Not through AKA_CONSOLE_CMD: the name is no C identifier.
static aka_console_cmd_t play_queue_node = {
    .name = "play-queue", .help = "play the queue from its first entry", .fn = cmd_play_queue};

__attribute__((constructor)) static void register_play_queue(void)
{
    aka_console_register(&play_queue_node);
}
