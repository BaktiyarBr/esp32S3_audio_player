// The `mpd` command.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console.h"
#include "aka_mpd_priv.h"
#include "aka_settings.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#define MPD_USAGE                                                                 \
    "usage: mpd artists [page] | albums [artist] | tracks <artist> <album> | "    \
    "search <text> | play [pos] | playid <id> | pause | stop | next | prev | "    \
    "seek <s> | clear | add <uri> | status | password"
#define CONNECT_WAIT_MS 10000
#define ANSWER_WAIT_MS 12000
#define POLL_MS 20
#define TYPING_WAIT_MS 30000
#define LINE_FEED_WAIT_MS 20
#define MS_PER_SECOND 1000
#define SECONDS_MAX 86400
#define NOT_MINE (-2) // neither ESP_OK nor any esp_err_t (ESP_FAIL is -1)

static bool wait_connected(void)
{
    for (int waited = 0; !aka_mpd_connected(); waited += POLL_MS) {
        if (waited >= CONNECT_WAIT_MS) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    return true;
}

static void print_page(const aka_mpd_query_t *query, const aka_mpd_page_t *page, uint32_t ms)
{
    static const char *const PLURAL[] = {"artists", "albums", "tracks", "tracks"};
    static const char *const SINGLE[] = {"artist", "album", "track", "track"};
    printf("mpd: %s=%u ms=%u%s\n", PLURAL[query->kind],
           page->total > 0 ? page->total : page->count, (unsigned)ms,
           page->more ? " more=1" : "");
    for (unsigned i = 0; i < page->count; i++) {
        const aka_mpd_entry_t *entry = &page->entries[i];
        if (entry->uri[0] != '\0') {
            printf("mpd: %s n=%u name=%s uri=%s\n", SINGLE[query->kind], page->offset + i,
                   entry->name, entry->uri);
        } else {
            printf("mpd: %s n=%u name=%s\n", SINGLE[query->kind], page->offset + i, entry->name);
        }
    }
}

static esp_err_t fetch(const aka_mpd_query_t *query, aka_mpd_page_t *page)
{
    // Entering the mode and connecting are not part of the listing's time.
    esp_err_t err = aka_mpd_open();
    if (err != ESP_OK) {
        return err;
    }
    if (!wait_connected()) {
        return aka_console_fail("not connected");
    }
    const TickType_t since = xTaskGetTickCount();
    uint32_t ticket = 0;
    err = aka_mpd_browse(query, &ticket);
    if (err != ESP_OK) {
        return err;
    }
    uint32_t ms = 0;
    do {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        ms = pdTICKS_TO_MS(xTaskGetTickCount() - since);
        err = aka_mpd_page(ticket, page);
    } while (err == ESP_ERR_NOT_FINISHED && ms < ANSWER_WAIT_MS);
    if (err != ESP_OK) {
        return aka_console_fail("no list");
    }
    print_page(query, page, ms);
    return ESP_OK;
}

static esp_err_t list(const aka_mpd_query_t *query)
{
    aka_mpd_page_t *page = aka_mpd_port_alloc(sizeof(*page));
    if (page == NULL) {
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t err = fetch(query, page);
    aka_mpd_port_free(page);
    return err;
}

static bool number_in(const char *text, long max, long *out)
{
    char *end = NULL;
    const long number = strtol(text, &end, 10);
    *out = number;
    return end != text && *end == '\0' && number >= 0 && number <= max;
}

// The list verbs. NOT_MINE: not one of them, or bad arguments.
static int browse(int argc, char **argv)
{
    aka_mpd_query_t *query = aka_mpd_port_alloc(sizeof(*query));
    if (query == NULL) {
        return ESP_ERR_NO_MEM;
    }
    memset(query, 0, sizeof(*query));
    const char *verb = argv[1];
    bool good = false;
    long page = 1;
    if (strcmp(verb, "artists") == 0 && argc <= 3) {
        query->kind = AKA_MPD_ARTISTS;
        good = argc == 2 || (number_in(argv[2], 1000000, &page) && page >= 1);
        query->offset = (unsigned)(page - 1) * AKA_MPD_PAGE;
    } else if (strcmp(verb, "albums") == 0 && argc <= 3) {
        query->kind = AKA_MPD_ALBUMS;
        query->any_artist = argc == 2;
        aka_mpd_copy(query->artist, sizeof(query->artist), argc == 3 ? argv[2] : "");
        good = true;
    } else if (strcmp(verb, "tracks") == 0 && argc == 4) {
        query->kind = AKA_MPD_TRACKS;
        aka_mpd_copy(query->artist, sizeof(query->artist), argv[2]);
        aka_mpd_copy(query->album, sizeof(query->album), argv[3]);
        good = true;
    } else if (strcmp(verb, "search") == 0 && argc == 3) {
        query->kind = AKA_MPD_SEARCH;
        aka_mpd_copy(query->search, sizeof(query->search), argv[2]);
        good = true;
    }
    const int result = good ? list(query) : NOT_MINE;
    aka_mpd_port_free(query);
    return result;
}

static esp_err_t status(void)
{
    static const char *const STATES[] = {"stop", "play", "pause"};
    const esp_err_t err = aka_mpd_open();
    if (err != ESP_OK) {
        return err;
    }
    if (!wait_connected()) {
        printf("mpd: state=offline\n");
        return aka_console_fail("not connected");
    }
    aka_mpd_view_t now;
    aka_mpd_rtos_view(&now);
    printf("mpd: state=%s song=%d elapsed=%u duration=%u queue=%u volume=%d listening=%d\n",
           STATES[now.status.state], now.status.song_pos,
           (unsigned)(now.status.elapsed_ms / MS_PER_SECOND),
           (unsigned)(now.status.duration_ms / MS_PER_SECOND), now.status.queue_length,
           now.status.volume, now.listening ? 1 : 0);
    if (now.song.file[0] != '\0') {
        printf("mpd: title=%s artist=%s album=%s\n", now.song.title, now.song.artist,
               now.song.album);
    }
    return ESP_OK;
}

static bool read_byte(char *c, uint32_t wait_ms)
{
    return uart_read_bytes(CONFIG_ESP_CONSOLE_UART_NUM, c, 1, pdMS_TO_TICKS(wait_ms)) == 1;
}

// The next line as typed, not echoed: a password must not show on the console.
static bool read_hidden(char *out, size_t size)
{
    size_t length = 0;
    char c = 0;
    // The command's own line may still have its line feed on the way.
    bool have = read_byte(&c, LINE_FEED_WAIT_MS) && c != '\n';
    for (;;) {
        if (!have && !read_byte(&c, TYPING_WAIT_MS)) {
            return false;
        }
        have = false;
        if (c == '\r' || c == '\n') {
            break;
        }
        if (c == '\b' || c == 0x7f) {
            length -= length > 0 ? 1 : 0;
        } else if (length + 1 < size) {
            out[length++] = c;
        }
    }
    out[length] = '\0';
    return true;
}

static esp_err_t password(void)
{
    char text[AKA_MPD_PASSWORD_BYTES];
    printf("mpd: type the password and press Enter (nothing is shown; empty removes it)\n");
    fflush(stdout);
    const bool typed = read_hidden(text, sizeof(text));
    const esp_err_t err = typed ? aka_settings_set_str("mpd_password", text) : ESP_ERR_TIMEOUT;
    memset(text, 0, sizeof(text));
    if (err != ESP_OK) {
        return aka_console_fail(typed ? "not saved" : "nothing typed");
    }
    printf("mpd: password saved\n");
    return ESP_OK;
}

// Verbs without an argument.
static int simple(const char *verb)
{
    if (strcmp(verb, "play") == 0) {
        return aka_mpd_play();
    }
    if (strcmp(verb, "pause") == 0) {
        return aka_mpd_pause();
    }
    if (strcmp(verb, "stop") == 0) {
        return aka_mpd_stop();
    }
    if (strcmp(verb, "next") == 0) {
        return aka_mpd_next();
    }
    if (strcmp(verb, "prev") == 0) {
        return aka_mpd_prev();
    }
    if (strcmp(verb, "clear") == 0) {
        return aka_mpd_clear();
    }
    if (strcmp(verb, "status") == 0) {
        return status();
    }
    if (strcmp(verb, "password") == 0) {
        return password();
    }
    return NOT_MINE;
}

// Verbs with one argument.
static int with_argument(const char *verb, const char *argument)
{
    long number = 0;
    if (strcmp(verb, "add") == 0) {
        return aka_mpd_add(argument);
    }
    if (strcmp(verb, "play") == 0 && number_in(argument, INT32_MAX, &number)) {
        return aka_mpd_play_pos((unsigned)number);
    }
    if (strcmp(verb, "playid") == 0 && number_in(argument, INT32_MAX, &number)) {
        return aka_mpd_play_id((int)number);
    }
    if (strcmp(verb, "seek") == 0 && number_in(argument, SECONDS_MAX, &number)) {
        return aka_mpd_seek((uint32_t)number * MS_PER_SECOND);
    }
    return NOT_MINE;
}

static esp_err_t cmd_mpd(int argc, char **argv)
{
    int result = NOT_MINE;
    if (argc == 2) {
        result = simple(argv[1]);
    } else if (argc == 3) {
        result = with_argument(argv[1], argv[2]);
    }
    if (result == NOT_MINE && argc >= 2) {
        result = browse(argc, argv);
    }
    return result == NOT_MINE ? aka_console_fail(MPD_USAGE) : (esp_err_t)result;
}

AKA_CONSOLE_CMD(mpd, "Music Player Daemon: browse, queue, play, status", cmd_mpd);
