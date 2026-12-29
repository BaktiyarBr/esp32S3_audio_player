// The browse screens, driven by key events and `ui` commands, read back from
// what they hand to the looks' kit; the pictures from the framebuffer.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_console_priv.h"
#include "aka_lib_priv.h"
#include "aka_player_port.h"
#include "aka_queue.h"
#include "aka_session.h"
#include "browse_picker.h"
#include "browse_play.h"
#include "browse_port.h"
#include "browse_store.h"
#include "fake_ui.h"
#include "host_port.h"
#include "look_spy.h"
#include "unity.h"

#define QUERY_TEXT_BYTES 64

// What the heap stand-in of aka_tags allows for one PSRAM allocation.
size_t aka_test_psram_limit = SIZE_MAX;

// ---- the library: the real queries on a built index ----

static aka_lib_builder_t *builder;
static aka_lib_index_t *library;
static struct {
    int calls;
    int searches;
    char search_text[QUERY_TEXT_BYTES];
    size_t largest_page;
} queries;

esp_err_t aka_library_query(const aka_library_query_t *query, aka_library_item_t *items,
                            size_t max_items, aka_library_result_t *result)
{
    queries.calls++;
    queries.largest_page = max_items > queries.largest_page ? max_items : queries.largest_page;
    if (query->kind == AKA_LIBRARY_SEARCH && query->text[0] != '\0') {
        queries.searches++;
        snprintf(queries.search_text, sizeof(queries.search_text), "%s", query->text);
    }
    *result = (aka_library_result_t){0};
    if (library == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return aka_lib_run_query(library, aka_browse_port_root(), query, items, max_items, result);
}

static void add_track(const char *folder, const char *file, const char *title, const char *artist,
                      const char *album, uint16_t number)
{
    char name[AKA_LIBRARY_PATH_BYTES];
    snprintf(name, sizeof(name), "%s%s%s", folder, folder[0] != '\0' ? "/" : "", file);
    test_file(name, "x");
    const aka_lib_entry_t entry = {
        .folder = folder,
        .file = file,
        .title = title,
        .artist = artist,
        .album = album,
        .album_artist = artist,
        .genre = "Rock",
        .track = number,
    };
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &entry));
}

static void load_library(void)
{
    uint8_t *image = NULL;
    size_t bytes = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_finish(builder, &image, &bytes));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_index_open(image, bytes, &library));
}

// Two albums of one artist, one of another, and one untagged file at the root.
static void small_library(void)
{
    add_track("Music", "a1.flac", "Angel", "Massive", "Mezzanine", 1);
    add_track("Music", "a2.flac", "Teardrop", "Massive", "Mezzanine", 2);
    add_track("Music", "a3.flac", "Inertia", "Massive", "Mezzanine", 3);
    add_track("Music/Old", "b1.flac", "Safe", "Massive", "Blue Lines", 1);
    add_track("Other", "c1.flac", "Airbag", "Radio", "OK Computer", 1);
    add_track("", "test.flac", "test", "Unknown", "Unknown", 0);
    load_library();
}

// The tags of tools/fixture_library.py, which eval E-1 is written for.
static void big_library(int count)
{
    for (int i = 0; i < count; i++) {
        char folder[16];
        char file[16];
        char title[24];
        char artist[24];
        char album[24];
        const int albums = 40;
        snprintf(folder, sizeof(folder), "lib/%03d", i / 100);
        snprintf(file, sizeof(file), "t%05d.mp3", i);
        snprintf(title, sizeof(title), "Song %d", i + 1);
        snprintf(artist, sizeof(artist), "Artist %d", i % albums % 20 + 1);
        snprintf(album, sizeof(album), "Album %d", i % albums + 1);
        add_track(folder, file, title, artist, album, (uint16_t)(i / albums + 1));
    }
    load_library();
}

esp_err_t aka_library_letter(const aka_library_query_t *query, size_t at, int step,
                             aka_library_letter_t *out)
{
    queries.calls++;
    if (library == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    return aka_lib_run_letter(library, query, at, step, out);
}

// ---- the player and the queue's port ----

static struct {
    int starts;
    esp_err_t result;
    aka_session_state_t state;
} player;

esp_err_t aka_session_info(aka_session_info_t *out)
{
    *out = (aka_session_info_t){.state = player.state};
    return ESP_OK;
}

esp_err_t aka_player_play_queue(void)
{
    player.starts++;
    aka_queue_entry_t entry;
    (void)aka_player_queue_first(&entry);
    return player.result;
}

void aka_player_port_lock(aka_player_lock_t lock)
{
    (void)lock;
}

void aka_player_port_unlock(aka_player_lock_t lock)
{
    (void)lock;
}

void *aka_player_port_alloc(size_t bytes)
{
    return malloc(bytes);
}

void aka_player_port_free(void *memory)
{
    free(memory);
}

uint32_t aka_player_port_random(void)
{
    static uint32_t state = 7;
    state = state * 1103515245u + 12345u;
    return state >> 8;
}

// ---- reading what the screen hands to the kit ----

static const char *label(int index)
{
    return index >= 0 && index < look_spy.count ? look_spy.labels[index] : "";
}

static const char *value(int index)
{
    return index >= 0 && index < look_spy.count ? look_spy.row_values[index] : "";
}

// A list whose row `at`, counted from 1, of `count` is the chosen one.
#define ASSERT_AT(at, of)                              \
    do {                                               \
        TEST_ASSERT_EQUAL(LOOK_SPY_ROWS, look_spy.kind); \
        TEST_ASSERT_EQUAL_INT((at) - 1, look_spy.selected); \
        TEST_ASSERT_EQUAL_INT((of), look_spy.count);   \
    } while (0)
#define ASSERT_ROW(index, expected) TEST_ASSERT_EQUAL_STRING(expected, label(index))
#define ASSERT_VALUE(index, expected) TEST_ASSERT_EQUAL_STRING(expected, value(index))

static bool shows_message(const char *text)
{
    return look_spy.kind == LOOK_SPY_NOTICE && strcmp(look_spy.text, text) == 0;
}

// What is typed, as the picker shows it.
#define ASSERT_TYPED(expected)                           \
    do {                                                 \
        TEST_ASSERT_EQUAL(LOOK_SPY_PICKER, look_spy.kind); \
        TEST_ASSERT_EQUAL_STRING(expected, look_spy.text); \
    } while (0)

// ---- keys ----

static void command(const char *line)
{
    aka_console_execute(line);
    fake_ui_pump();
}

static void turn(int steps)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps);
}

static void push(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}

static void hold(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
}

static void back(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
}

static void toast_gone(void)
{
    fake_ui_advance(AKA_UI_TOAST_MS + 10);
}

static const char *queued(size_t index)
{
    static aka_queue_entry_t entry;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_get(index, &entry));
    return entry.path + strlen(aka_browse_port_root());
}

void setUp(void)
{
    test_card_new();
    builder = aka_lib_builder_new();
    library = NULL;
    memset(&queries, 0, sizeof(queries));
    memset(&player, 0, sizeof(player));
    aka_queue_clear();
    fake_ui_start();
    aka_look_set(AKA_LOOK_CASSETTE);
    // Another screen than the last test's starts it afresh.
    command("ui show genres");
    command("ui show demo");
}

void tearDown(void)
{
    aka_lib_builder_free(builder);
    aka_lib_index_free(library);
    test_card_remove();
}

#include "browse_cases.h"
#include "browse_letter_cases.h"

int main(void)
{
    UNITY_BEGIN();
    RUN_CASES();
    RUN_LETTER_CASES();
    return UNITY_END();
}
