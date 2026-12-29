// An index built from made-up tracks: sorting, search, browsing and the checks
// on loading it.
#include <stdio.h>
#include <string.h>

#include "aka_lib_priv.h"
#include "unity.h"

#define ROOT "/sdcard"

static aka_lib_builder_t *builder;
static aka_lib_index_t *loaded;
static aka_library_item_t items[AKA_LIBRARY_PAGE];
static aka_library_result_t result;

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

static void add(const char *folder, const char *title, const char *artist, const char *album,
                uint16_t disc, uint16_t track)
{
    static int serial;
    char file[32];
    snprintf(file, sizeof(file), "%04d.mp3", serial++);
    const aka_lib_entry_t entry = {
        .folder = folder,
        .file = file,
        .title = title,
        .artist = artist,
        .album = album,
        .album_artist = artist,
        .genre = "Rock",
        .disc = disc,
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

static esp_err_t ask(aka_library_query_kind_t kind, const char *text, uint32_t album,
                     uint32_t offset)
{
    const aka_library_query_t query = {
        .kind = kind, .text = text, .album_id = album, .offset = offset};
    return aka_lib_run_query(loaded, ROOT, &query, items, AKA_LIBRARY_PAGE, &result);
}

static void assert_names(const char *const *names, size_t count)
{
    TEST_ASSERT_EQUAL_size_t(count, result.count);
    for (size_t i = 0; i < count; i++) {
        TEST_ASSERT_EQUAL_STRING(names[i], items[i].name);
    }
}

static void test_artists_and_albums_sort_without_case_and_the(void)
{
    add("", "1", "Zed", "zulu", 1, 1);
    add("", "2", "The Beatles", "The Abbey", 1, 1);
    add("", "3", "abba", "Arrival", 1, 1);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_ARTISTS, NULL, 0, 0));
    assert_names((const char *const[]){"abba", "The Beatles", "Zed"}, 3);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_ALBUMS, NULL, 0, 0));
    assert_names((const char *const[]){"The Abbey", "Arrival", "zulu"}, 3);
    TEST_ASSERT_EQUAL_STRING("The Beatles", items[0].artist);
    TEST_ASSERT_EQUAL_UINT32(1, items[0].tracks);
}

static void test_tracks_sort_by_disc_track_and_title(void)
{
    add("", "second disc", "a", "x", 2, 1);
    add("", "b title", "a", "x", 1, 2);
    add("", "A title", "a", "x", 1, 2);
    add("", "no disc number", "a", "x", 0, 1);
    add("", "tenth", "a", "x", 1, 10);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_TRACKS, NULL, 0, 0));
    assert_names(
        (const char *const[]){"no disc number", "A title", "b title", "tenth", "second disc"}, 5);
}

static void test_search_ignores_case_and_accents(void)
{
    add("", "Th\xc3\xa9\xc3\xa2tre", "a", "x", 1, 1); // Théâtre
    add("", "other", "Bj\xc3\xb6rk", "Homogenic", 1, 1);
    add("", "plain", "z", "Caf\xc3\xa9", 1, 1);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "eat", 0, 0));
    assert_names((const char *const[]){"Th\xc3\xa9\xc3\xa2tre"}, 1);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "BJORK", 0, 0)); // artist
    assert_names((const char *const[]){"other"}, 1);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "cafe", 0, 0)); // album
    assert_names((const char *const[]){"plain"}, 1);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "nothing", 0, 0));
    TEST_ASSERT_EQUAL_size_t(0, result.total);
}

// Search must agree with strstr() wherever the text lies in the title.
static void test_search_finds_every_substring(void)
{
    static const char *const titles[] = {"abracadabra", "aaaaab", "mississippi", "x"};
    static const char *const needles[] = {"a",     "abra", "cad",  "dabra", "aab", "aaaaab",
                                          "issip", "ppi",  "miss", "sis",   "x",   "xx",
                                          "abc",   "b",    "raca", "pi",    "ssi", "zz"};
    const size_t count = sizeof(titles) / sizeof(titles[0]);
    for (size_t i = 0; i < count; i++) {
        add("", titles[i], "q", "q", 1, (uint16_t)(i + 1));
    }
    load();
    for (size_t n = 0; n < sizeof(needles) / sizeof(needles[0]); n++) {
        size_t expected = strstr("q", needles[n]) != NULL ? count : 0;
        for (size_t i = 0; expected < count && i < count; i++) {
            expected += strstr(titles[i], needles[n]) != NULL;
        }
        TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, needles[n], 0, 0));
        TEST_ASSERT_EQUAL_size_t_MESSAGE(expected, result.total, needles[n]);
    }
}

static void test_pages_of_fifty_with_an_offset(void)
{
    for (int i = 0; i < 120; i++) {
        char title[16];
        snprintf(title, sizeof(title), "song %03d", i);
        add("many", title, "a", "x", 1, (uint16_t)(i + 1));
    }
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "song", 0, 0));
    TEST_ASSERT_EQUAL_size_t(50, result.count);
    TEST_ASSERT_EQUAL_size_t(120, result.total);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "song", 0, 100));
    TEST_ASSERT_EQUAL_size_t(20, result.count);
    TEST_ASSERT_EQUAL_STRING("song 100", items[0].name);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_TRACKS, NULL, 0, 119));
    assert_names((const char *const[]){"song 119"}, 1);
    TEST_ASSERT_EQUAL_size_t(120, result.total);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_TRACKS, NULL, 0, 500));
    TEST_ASSERT_EQUAL_size_t(0, result.count);
    TEST_ASSERT_EQUAL_size_t(120, result.total);
}

static void test_albums_of_an_artist_or_album_artist(void)
{
    const aka_lib_entry_t guest = {
        .folder = "",
        .file = "g.mp3",
        .title = "g",
        .artist = "Guest",
        .album = "Mix",
        .album_artist = "Various Artists",
        .genre = "Pop",
    };
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &guest));
    add("", "own", "Guest", "Solo", 1, 1);
    add("", "else", "Other", "Else", 1, 1);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_ALBUMS, "guest", 0, 0));
    assert_names((const char *const[]){"Mix", "Solo"}, 2);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_ALBUMS, "various artists", 0, 0));
    assert_names((const char *const[]){"Mix"}, 1);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_ALBUMS, "nobody", 0, 0));
    TEST_ASSERT_EQUAL_size_t(0, result.total);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, ask(AKA_LIBRARY_TRACKS, NULL, 3, 0));
}

static void test_genres_count_their_tracks(void)
{
    add("", "1", "a", "x", 1, 1);
    add("", "2", "a", "x", 1, 2);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_GENRES, NULL, 0, 0));
    assert_names((const char *const[]){"Rock"}, 1);
    TEST_ASSERT_EQUAL_UINT32(2, items[0].tracks);
}

static void test_folders_list_subfolders_then_tracks(void)
{
    add("lib/001", "deep", "a", "x", 1, 1);
    add("lib/000", "deep too", "a", "x", 1, 2);
    add("lib", "shallow", "a", "x", 1, 3);
    add("lib 2", "beside", "a", "x", 1, 4);
    add("", "top", "a", "x", 1, 5);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_FOLDER, "/sdcard", 0, 0));
    assert_names((const char *const[]){"lib", "lib 2", "top"}, 3);
    TEST_ASSERT_EQUAL_UINT32(3, items[0].tracks);
    TEST_ASSERT_EQUAL_STRING("/sdcard/lib", items[0].path);
    TEST_ASSERT_EQUAL_STRING("/sdcard/0004.mp3" + 12, items[2].path + 12);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_FOLDER, "Lib/", 0, 0));
    assert_names((const char *const[]){"000", "001", "shallow"}, 3);
    TEST_ASSERT_EQUAL_STRING("/sdcard/lib/000", items[0].path);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_FOLDER, "/sdcard/lib/000", 0, 0));
    assert_names((const char *const[]){"deep too"}, 1);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_NOT_FOUND, ask(AKA_LIBRARY_FOLDER, "nowhere", 0, 0));
}

// A scan never writes such a title, but a file from elsewhere may hold one.
static void test_a_title_longer_than_search_holds_does_not_upset_it(void)
{
    static char title[70000];
    memset(title, 'a', sizeof(title) - 1);
    add("", title, "q", "q", 1, 1);
    add("", "after it", "q", "q", 1, 2);
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "after", 0, 0));
    assert_names((const char *const[]){"after it"}, 1);
}

static void test_an_empty_library(void)
{
    load();
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_ARTISTS, NULL, 0, 0));
    TEST_ASSERT_EQUAL_size_t(0, result.total);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_FOLDER, "", 0, 0));
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "a", 0, 0));
}

static uint8_t *small_image(size_t *bytes)
{
    add("", "1", "a", "x", 1, 1);
    uint8_t *image = NULL;
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_finish(builder, &image, bytes));
    return image;
}

static void test_a_damaged_index_is_refused(void)
{
    size_t bytes = 0;
    uint8_t *image = small_image(&bytes);
    image[bytes - 2] ^= 1;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_CRC, aka_lib_index_open(image, bytes, &loaded));
    TEST_ASSERT_NULL(loaded);
}

static void test_a_cut_index_is_refused(void)
{
    size_t bytes = 0;
    uint8_t *image = small_image(&bytes);
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_CRC, aka_lib_index_open(image, bytes - 1, &loaded));
}

static void test_another_version_is_refused(void)
{
    size_t bytes = 0;
    uint8_t *image = small_image(&bytes);
    ((aka_lib_header_t *)image)->version = AKA_LIB_VERSION + 1;
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_VERSION, aka_lib_index_open(image, bytes, &loaded));
}

// NFR-2: 20 000 tracks with names of a usual length.
static void test_twenty_thousand_tracks_fit_in_the_budget(void)
{
    for (int i = 0; i < 20000; i++) {
        char folder[32];
        char title[48];
        char artist[32];
        char album[32];
        snprintf(folder, sizeof(folder), "Music/folder %03d", i / 100);
        snprintf(title, sizeof(title), "A song title of usual length %05d", i);
        snprintf(artist, sizeof(artist), "Some artist %d", i % 400);
        snprintf(album, sizeof(album), "Some album %d", i % 1600);
        add(folder, title, artist, album, 1, (uint16_t)(i / 1600 + 1));
    }
    load();
    TEST_ASSERT_EQUAL_UINT32(20000, loaded->header->track_count);
    TEST_ASSERT_TRUE(loaded->memory_bytes <= AKA_LIB_BUDGET_BYTES);
    TEST_ASSERT_EQUAL_INT(ESP_OK, ask(AKA_LIBRARY_SEARCH, "a", 0, 0));
    TEST_ASSERT_EQUAL_size_t(20000, result.total);
}

static void test_tracks_over_the_budget_are_refused(void)
{
    char title[128];
    memset(title, 'a', sizeof(title) - 1);
    title[sizeof(title) - 1] = '\0';
    const aka_lib_entry_t entry = {
        .folder = "",
        .file = "f.mp3",
        .title = title,
        .artist = "a",
        .album = "x",
        .album_artist = "a",
        .genre = "g",
    };
    esp_err_t err = ESP_OK;
    int added = 0;
    for (; err == ESP_OK && added < 40000; added++) {
        err = aka_lib_builder_add(builder, &entry);
    }
    TEST_ASSERT_EQUAL_INT(ESP_ERR_INVALID_SIZE, err);
    load();
    printf("budget: tracks=%d bytes=%zu\n", added - 1, loaded->memory_bytes);
    TEST_ASSERT_TRUE(loaded->memory_bytes <= AKA_LIB_BUDGET_BYTES);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_artists_and_albums_sort_without_case_and_the);
    RUN_TEST(test_tracks_sort_by_disc_track_and_title);
    RUN_TEST(test_search_ignores_case_and_accents);
    RUN_TEST(test_search_finds_every_substring);
    RUN_TEST(test_pages_of_fifty_with_an_offset);
    RUN_TEST(test_albums_of_an_artist_or_album_artist);
    RUN_TEST(test_genres_count_their_tracks);
    RUN_TEST(test_folders_list_subfolders_then_tracks);
    RUN_TEST(test_a_title_longer_than_search_holds_does_not_upset_it);
    RUN_TEST(test_an_empty_library);
    RUN_TEST(test_a_damaged_index_is_refused);
    RUN_TEST(test_a_cut_index_is_refused);
    RUN_TEST(test_another_version_is_refused);
    RUN_TEST(test_twenty_thousand_tracks_fit_in_the_budget);
    RUN_TEST(test_tracks_over_the_budget_are_refused);
    return UNITY_END();
}
