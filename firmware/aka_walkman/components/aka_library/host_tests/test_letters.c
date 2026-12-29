// Where the letters of the alphabetical lists begin, on a built index.
#include <stdio.h>
#include <string.h>

#include "aka_lib_priv.h"
#include "unity.h"

static aka_lib_builder_t *builder;
static aka_lib_index_t *loaded;
static aka_library_letter_t letter;

void setUp(void)
{
    builder = aka_lib_builder_new();
    loaded = NULL;
}

void tearDown(void)
{
    aka_lib_builder_free(builder);
    aka_lib_index_free(loaded);
}

static void add(const char *artist, const char *album, const char *genre, uint16_t track)
{
    static int serial;
    char file[32];
    snprintf(file, sizeof(file), "%04d.mp3", serial++);
    const aka_lib_entry_t entry = {
        .folder = "",
        .file = file,
        .title = "t",
        .artist = artist,
        .album = album,
        .album_artist = artist,
        .genre = genre,
        .track = track,
    };
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &entry));
}

static void load(void)
{
    uint8_t *image = NULL;
    size_t bytes = 0;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_finish(builder, &image, &bytes));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_index_open(image, bytes, &loaded));
}

static esp_err_t run(aka_library_query_kind_t kind, const char *text, size_t at, int step)
{
    const aka_library_query_t query = {.kind = kind, .text = text};
    return aka_lib_run_letter(loaded, &query, at, step, &letter);
}

static void assert_jump(aka_library_query_kind_t kind, const char *text, size_t at, int step,
                        const char *expected, size_t index)
{
    TEST_ASSERT_EQUAL_INT(ESP_OK, run(kind, text, at, step));
    TEST_ASSERT_EQUAL_STRING(expected, letter.letter);
    TEST_ASSERT_EQUAL_size_t(index, letter.index);
}

#define ARTISTS(at, step, expected, index) \
    assert_jump(AKA_LIBRARY_ARTISTS, NULL, at, step, expected, index)

static void test_letters_follow_the_order_of_the_names(void)
{
    // In the order of the list: 10cc, ¿Qué?, The Beatles, björk, Ólafur,
    // Oasis comes before it, ZZ, {x}, Γ, Ария, Ёлка, кино.
    static const char *const names[] = {
        "10cc",
        "\xc2\xbfQu\xc3\xa9?",        // ¿Qué?
        "The Beatles",
        "bj\xc3\xb6rk",               // björk
        "Oasis",
        "\xc3\x93lafur",              // Ólafur
        "ZZ",
        "{x}",
        "\xce\x93",                   // Γ
        "\xd0\x81\xd0\xbb\xd0\xba\xd0\xb0",     // Ёлка
        "\xd0\x90\xd1\x80\xd0\xb8\xd1\x8f",     // Ария
        "\xd0\xba\xd0\xb8\xd0\xbd\xd0\xbe",     // кино
    };
    const size_t count = sizeof(names) / sizeof(names[0]);
    for (size_t i = 0; i < count; i++) {
        add(names[i], "x", "Rock", 1);
    }
    load();

    ARTISTS(0, 0, "#", 0);
    ARTISTS(0, 1, "B", 1); // the Beatles and björk
    ARTISTS(2, 0, "B", 1); // the first of its letter
    ARTISTS(2, 1, "O", 3);
    ARTISTS(4, 0, "O", 3); // Ólafur, after Oasis
    ARTISTS(4, 1, "Z", 5);
    ARTISTS(5, 1, "#", 6); // {x}, ¿Qué? and Γ, after the Latin letters
    ARTISTS(8, 0, "#", 6);
    ARTISTS(6, 1, "\xd0\x81", 9);             // Ё
    ARTISTS(9, 1, "\xd0\x90", 10);            // А
    ARTISTS(10, 1, "\xd0\x9a", 11);           // the small к as a capital
    ARTISTS(11, 1, "\xd0\x9a", 11);           // the last one: stays
    ARTISTS(11, -1, "\xd0\x90", 10);
    ARTISTS(4, -1, "B", 1); // from the middle of a letter
    ARTISTS(1, -1, "#", 0);
    ARTISTS(0, -1, "#", 0); // the first one: stays
    ARTISTS(999, 0, "\xd0\x9a", count - 1);
}

static void test_albums_genres_and_the_albums_of_an_artist(void)
{
    add("Solo", "The Abbey", "Ambient", 1);
    add("Solo", "Cars", "Blues", 1);
    add("Other", "Blue", "Blues", 1);
    add("Solo", "Door", "The Chant", 1);
    load();
    // Abbey, Blue, Cars, Door; Solo's: Abbey, Cars, Door.
    assert_jump(AKA_LIBRARY_ALBUMS, NULL, 0, 1, "B", 1);
    assert_jump(AKA_LIBRARY_ALBUMS, "solo", 0, 1, "C", 1);
    assert_jump(AKA_LIBRARY_ALBUMS, "solo", 2, -1, "C", 1);
    assert_jump(AKA_LIBRARY_ALBUMS, "solo", 2, 1, "D", 2);
    // A genre keeps its "The ".
    assert_jump(AKA_LIBRARY_GENRES, NULL, 1, 1, "T", 2);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, run(AKA_LIBRARY_ALBUMS, "nobody", 0, 1));
}

static void test_tracks_are_listed_by_the_letters_of_their_albums(void)
{
    add("a", "Blue", "x", 1);
    add("a", "Blue", "x", 2);
    add("a", "Bold", "x", 1);
    add("a", "Cars", "x", 1);
    add("a", "Cars", "x", 2);
    load();

    assert_jump(AKA_LIBRARY_SEARCH, "", 1, 0, "B", 0);
    assert_jump(AKA_LIBRARY_SEARCH, "", 1, 1, "C", 3);
    assert_jump(AKA_LIBRARY_SEARCH, "", 4, 1, "C", 3); // the last letter: stays
    assert_jump(AKA_LIBRARY_SEARCH, "", 4, -1, "B", 0);
    assert_jump(AKA_LIBRARY_SEARCH, "", 2, -1, "B", 0);
}

static void test_lists_without_letters(void)
{
    add("a", "b", "c", 1);
    load();

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, run(AKA_LIBRARY_SEARCH, "a", 0, 1));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, run(AKA_LIBRARY_TRACKS, NULL, 0, 1));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_SUPPORTED, run(AKA_LIBRARY_FOLDER, "", 0, 1));
}

static void test_an_empty_library_has_no_letters(void)
{
    load();

    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, run(AKA_LIBRARY_ARTISTS, NULL, 0, 1));
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, run(AKA_LIBRARY_SEARCH, "", 0, 1));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_letters_follow_the_order_of_the_names);
    RUN_TEST(test_albums_genres_and_the_albums_of_an_artist);
    RUN_TEST(test_tracks_are_listed_by_the_letters_of_their_albums);
    RUN_TEST(test_lists_without_letters);
    RUN_TEST(test_an_empty_library_has_no_letters);
    return UNITY_END();
}
