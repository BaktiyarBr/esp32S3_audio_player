// The cases of test_browse.c.
#pragma once

// ---- eval E-7: an empty library ----

static void test_empty_library_shows_no_music(void)
{
    static const char *const screens[] = {"albums", "artists", "genres", "tracks", "folders"};
    for (size_t i = 0; i < sizeof(screens) / sizeof(screens[0]); i++) {
        char line[32];
        snprintf(line, sizeof(line), "ui show %s", screens[i]);
        command(line);
        TEST_ASSERT_TRUE(shows_message("No music"));
    }
}

// ---- eval E-1: the albums list ----

static void test_albums_list_of_500_tracks(void)
{
    big_library(500);
    command("ui show albums");

    ASSERT_AT(1, 40);
    ASSERT_ROW(0, "Album 1");
    ASSERT_VALUE(0, ""); // an album has no length
}

static void queue_file(const char *name)
{
    aka_queue_entry_t entry = {0};
    snprintf(entry.path, sizeof(entry.path), "%s", test_path(name));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_append(&entry));
}

// ---- the mock-up's tracks (ticket 056, E-2 and E-3) ----

static const struct {
    const char *title;
    unsigned seconds;
} MOCK[] = {
    {"Teardrop", 330},     {"So What", 562}, {"Paranoid Android", 387},
    {"Группа крови", 285}, {"Jóga", 305},    {"Shine On You Crazy Diamond", 811},
    {"Hoppípolla", 268},   {"Aja", 480},
};
#define MOCK_COUNT ((int)(sizeof(MOCK) / sizeof(MOCK[0])))
#define PICTURE_ALLOWED 40 // of the 4032 pixels

// One album in the mock-up's order, the files in the folder "mock".
static void mock_library(void)
{
    for (int i = 0; i < MOCK_COUNT; i++) {
        char file[16];
        snprintf(file, sizeof(file), "%d.flac", i);
        char name[32];
        snprintf(name, sizeof(name), "mock/%s", file);
        test_file(name, "x");
        const aka_lib_entry_t entry = {
            .folder = "mock",
            .file = file,
            .title = MOCK[i].title,
            .artist = "Mock",
            .album = "Mock",
            .album_artist = "Mock",
            .genre = "Rock",
            .track = (uint16_t)(i + 1),
            .duration_ms = MOCK[i].seconds * 1000u,
        };
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &entry));
    }
    load_library();
}

static void assert_picture(const char *name)
{
    static const char *const LOOKS[] = {"tape", "type"};
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        fake_ui_pump();
        fake_ui_advance(800); // past a slide
        char path[64];
        snprintf(path, sizeof(path), "screens/%s_%s.txt", LOOKS[look], name);
        fake_ui_assert_close(path, PICTURE_ALLOWED);
    }
}

static void test_the_library_looks_like_the_mock_up(void)
{
    mock_library();
    command("ui show albums");
    push();
    turn(2);

    ASSERT_AT(3, MOCK_COUNT);
    ASSERT_ROW(2, "Paranoid Android");
    ASSERT_VALUE(2, "6:27");
    ASSERT_VALUE(5, "13:31");
    assert_picture("library");
}

static void test_the_queue_looks_like_the_mock_up(void)
{
    mock_library();
    for (int i = 0; i < MOCK_COUNT; i++) {
        char name[32];
        snprintf(name, sizeof(name), "mock/%d.flac", i);
        queue_file(name);
    }
    command("ui show queue");

    ASSERT_AT(1, MOCK_COUNT);
    ASSERT_VALUE(0, "NOW");
    ASSERT_VALUE(2, "3");
    assert_picture("queue");
}

static void test_a_track_of_an_hour_shows_its_hours(void)
{
    test_file("long.flac", "x");
    const aka_lib_entry_t entry = {.folder = "",
                                   .file = "long.flac",
                                   .title = "Long",
                                   .artist = "A",
                                   .album = "B",
                                   .album_artist = "A",
                                   .genre = "Rock",
                                   .duration_ms = 3723 * 1000};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &entry));
    load_library();
    command("ui show tracks");
    ASSERT_VALUE(0, "1:02:03");
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_fav_add(test_path("long.flac")));
    command("ui show favourites");
    ASSERT_ROW(0, "Long"); // a file of a list gets the library's facts
    ASSERT_VALUE(0, "1:02:03");
}

static void test_the_picker_writes_what_has_no_letter(void)
{
    small_library();
    command("ui show search");
    TEST_ASSERT_EQUAL_STRING("Search", look_spy_toast()); // what is typed here
    TEST_ASSERT_EQUAL_INT(AKA_BROWSE_PICK_OK, look_spy.letter);
    TEST_ASSERT_TRUE(look_spy_drew("OK"));
    TEST_ASSERT_TRUE(look_spy_drew("DEL")); // beside it
    turn(-1);
    TEST_ASSERT_TRUE(look_spy_drew("DEL"));
    TEST_ASSERT_TRUE(look_spy_drew("OK"));
    turn(-1); // the space: a mark, no word
    TEST_ASSERT_EQUAL_INT(AKA_BROWSE_PICK_SPACE, look_spy.letter);
    push();
    ASSERT_TYPED(" ");
}

// ---- eval E-2 and E-3 ----

static void test_select_plays_the_track_and_queues_the_rest(void)
{
    small_library();
    command("ui show tracks");
    ASSERT_AT(1, 6);
    turn(1);
    command("ui key enc push");

    TEST_ASSERT_EQUAL_INT(1, player.starts);
    TEST_ASSERT_EQUAL_size_t(5, aka_queue_length());
    TEST_ASSERT_EQUAL_INT(0, aka_queue_current());
}

static void test_shuffle_still_starts_with_the_chosen_track(void)
{
    small_library();
    aka_queue_set_shuffle(true, 3);
    command("ui show albums");
    turn(1); // Mezzanine
    push();
    turn(1);
    push();

    aka_queue_entry_t entry;
    TEST_ASSERT_EQUAL_size_t(2, aka_queue_length());
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_get((size_t)aka_queue_current(), &entry));
    TEST_ASSERT_EQUAL_STRING("/Music/a2.flac", entry.path + strlen(aka_browse_port_root()));
    aka_queue_set_shuffle(false, 0);
}

static void test_a_track_whose_file_is_gone_leaves_the_queue_alone(void)
{
    small_library();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_queue_track(test_path("test.flac"), false));
    command("ui show tracks"); // the first is Music/Old/b1.flac
    TEST_ASSERT_EQUAL_INT(0, remove(test_path("Music/Old/b1.flac")));
    push();

    TEST_ASSERT_EQUAL_INT(0, player.starts);
    TEST_ASSERT_EQUAL_size_t(1, aka_queue_length());
    TEST_ASSERT_EQUAL_STRING("/test.flac", queued(0));
}

static void test_long_press_opens_the_track_menu(void)
{
    small_library();
    command("ui show tracks");
    command("ui key enc long");

    ASSERT_AT(2, 6); // below the name of the track
    TEST_ASSERT_TRUE(label(0)[0] != '\0');
    ASSERT_ROW(1, "Play next");
    ASSERT_ROW(2, "Add to queue");
    ASSERT_ROW(3, "Add to playlist");
    ASSERT_ROW(4, "Favourite on");
    ASSERT_ROW(5, "Play album");
}

static void test_menu_queues_next_and_last(void)
{
    small_library();
    command("ui show albums");
    turn(1); // Mezzanine
    push();
    turn(2);
    hold();
    turn(1); // add to queue
    push();
    turn(-1);
    hold();
    push(); // play next

    TEST_ASSERT_EQUAL_size_t(2, aka_queue_length());
    // Nothing plays, so "next" is the front of the queue.
    TEST_ASSERT_EQUAL_STRING("/Music/a2.flac", queued(0));
    TEST_ASSERT_EQUAL_STRING("/Music/a3.flac", queued(1));
    TEST_ASSERT_EQUAL_INT(0, player.starts);
    toast_gone();
    ASSERT_ROW(0, "Angel");
}

static void test_menu_play_album_starts_at_its_first_track(void)
{
    small_library();
    command("ui show tracks");
    // Tracks are in album order: Blue Lines, then Mezzanine.
    turn(3); // the last of Mezzanine
    hold();
    turn(4);
    push();

    TEST_ASSERT_EQUAL_INT(1, player.starts);
    TEST_ASSERT_EQUAL_size_t(3, aka_queue_length());
    TEST_ASSERT_EQUAL_STRING("/Music/a1.flac", queued(0));
}

static void test_menu_favourite_on_and_off(void)
{
    small_library();
    command("ui show tracks");
    hold();
    turn(3);
    push();
    TEST_ASSERT_TRUE(aka_browse_fav_has(test_path("Music/Old/b1.flac")));
    toast_gone();
    hold();
    ASSERT_ROW(4, "Favourite off");
    turn(3);
    push();
    TEST_ASSERT_FALSE(aka_browse_fav_has(test_path("Music/Old/b1.flac")));
}

static void test_favourites_screen_shows_titles_and_plays(void)
{
    small_library();
    command("ui show favourites");
    TEST_ASSERT_TRUE(shows_message("No favourites"));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_fav_add(test_path("Music/a2.flac")));
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_browse_fav_add(test_path("Music/Old/b1.flac")));
    command("ui show demo");
    command("ui show favourites");

    ASSERT_ROW(0, "Teardrop");
    ASSERT_ROW(1, "Safe");
    push();
    TEST_ASSERT_EQUAL_size_t(2, aka_queue_length());
    TEST_ASSERT_EQUAL_STRING("/Music/a2.flac", queued(0));
}

// ---- eval E-4: the queue ----

static void test_queue_marks_the_entry_play_would_start_with(void)
{
    small_library();
    queue_file("test.flac");
    command("ui show queue");

    ASSERT_AT(1, 1);
    ASSERT_ROW(0, "test");
    ASSERT_VALUE(0, "NOW");
}

static void test_queue_marks_the_current_entry(void)
{
    small_library();
    queue_file("Music/a1.flac");
    queue_file("Music/a2.flac");
    aka_queue_entry_t entry;
    TEST_ASSERT_TRUE(aka_player_queue_first(&entry));
    TEST_ASSERT_TRUE(aka_player_queue_next(false, &entry));
    command("ui show queue");

    ASSERT_AT(2, 2);
    ASSERT_ROW(0, "Angel");
    ASSERT_VALUE(0, "1");
    ASSERT_ROW(1, "Teardrop");
    ASSERT_VALUE(1, "NOW");
}

static void test_queue_marks_nothing_it_cannot_know(void)
{
    small_library();
    queue_file("Music/a1.flac");
    queue_file("Music/a2.flac");
    player.state = AKA_SESSION_PLAYING; // a file outside the queue
    command("ui show queue");
    ASSERT_VALUE(0, "1");
    ASSERT_VALUE(1, "2");

    player.state = AKA_SESSION_STOPPED;
    aka_queue_set_shuffle(true, 5);
    turn(1);
    ASSERT_VALUE(0, "1");
    ASSERT_VALUE(1, "2");
    aka_queue_set_shuffle(false, 0);
    turn(-1);
    ASSERT_VALUE(0, "NOW");
}

static void test_queue_is_read_again_at_a_key(void)
{
    small_library();
    queue_file("Music/a1.flac");
    command("ui show queue");
    queue_file("Music/a2.flac"); // from the console, say
    turn(1);
    ASSERT_AT(2, 2);
    ASSERT_ROW(1, "Teardrop");
    aka_queue_clear();
    turn(1);
    TEST_ASSERT_TRUE(shows_message("Queue empty"));
}

static void test_turning_an_unchanged_queue_asks_the_library_once(void)
{
    small_library();
    queue_file("Music/a1.flac");
    queue_file("Music/a2.flac");
    command("ui show queue");
    const int asked = queries.calls;
    turn(1);
    turn(-1);

    TEST_ASSERT_EQUAL_INT(asked, queries.calls);
    ASSERT_ROW(1, "Teardrop");
}

static void test_a_list_opened_before_the_library_loaded_fills_at_a_key(void)
{
    command("ui show albums");
    TEST_ASSERT_TRUE(shows_message("No music"));
    small_library();
    turn(1);
    ASSERT_AT(2, 4); // read, then turned
}

static void test_queue_long_press_deletes_after_the_popup(void)
{
    small_library();
    queue_file("Music/a1.flac");
    queue_file("Music/a2.flac");
    command("ui show queue");

    hold();
    back(); // no
    TEST_ASSERT_EQUAL_size_t(2, aka_queue_length());
    hold();
    push(); // yes
    TEST_ASSERT_EQUAL_size_t(1, aka_queue_length());
    TEST_ASSERT_EQUAL_STRING("/Music/a2.flac", queued(0));
    ASSERT_AT(1, 1);
    ASSERT_ROW(0, "Teardrop");
    ASSERT_VALUE(0, "NOW");
}

static void test_empty_queue(void)
{
    command("ui show queue");
    TEST_ASSERT_TRUE(shows_message("Queue empty"));
    push();
    hold();
    TEST_ASSERT_TRUE(shows_message("Queue empty"));
}

static void test_queue_delete_is_refused_when_the_queue_changed(void)
{
    small_library();
    queue_file("Music/a1.flac");
    queue_file("Music/a2.flac");
    command("ui show queue");
    hold();
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_queue_remove(0)); // behind the popup's back
    push();

    TEST_ASSERT_EQUAL_size_t(1, aka_queue_length());
    TEST_ASSERT_EQUAL_STRING("/Music/a2.flac", queued(0));
}

// ---- eval E-6: search ----

static void test_search_submits_the_typed_text_once(void)
{
    small_library();
    command("ui show search");
    turn(1); // from OK round to a
    push();
    turn(-1); // back to OK
    push();

    TEST_ASSERT_EQUAL_INT(1, queries.searches);
    TEST_ASSERT_EQUAL_STRING("a", queries.search_text);
    ASSERT_AT(1, 5);

    push();
    TEST_ASSERT_EQUAL_INT(1, player.starts);
    TEST_ASSERT_EQUAL_size_t(5, aka_queue_length());

    back();
    ASSERT_TYPED("a");
}

static void test_search_without_text_or_match(void)
{
    small_library();
    command("ui show search");
    push(); // OK with nothing typed
    TEST_ASSERT_EQUAL_INT(0, queries.searches);
    toast_gone();
    turn(-13); // z
    push();
    push();
    push();
    turn(13);
    push();
    TEST_ASSERT_EQUAL_STRING("zzz", queries.search_text);
    TEST_ASSERT_TRUE(shows_message("No results"));
}

// ---- lists longer than a page ----

static void test_scrolls_through_every_result_in_pages(void)
{
    big_library(130);
    command("ui show tracks");
    ASSERT_AT(1, 130);

    for (int i = 0; i < 129; i++) {
        fake_ui_advance(100); // a fast spin would jump from letter to letter
        turn(1);
    }
    ASSERT_AT(130, 130);
    TEST_ASSERT_EQUAL_size_t(AKA_LIBRARY_PAGE, queries.largest_page);
    TEST_ASSERT_TRUE(queries.calls < 10);
    TEST_ASSERT_TRUE(label(129)[0] != '\0');
    TEST_ASSERT_TRUE(label(126)[0] != '\0'); // the rows drawn above it are at hand

    turn(-200);
    ASSERT_AT(1, 130);
    ASSERT_ROW(0, "Song 1");
    turn(75);
    ASSERT_AT(76, 130);
    TEST_ASSERT_TRUE(label(72)[0] != '\0');
    TEST_ASSERT_TRUE(label(79)[0] != '\0');
    push();
    TEST_ASSERT_EQUAL_size_t(130 - 75, aka_queue_length());
}

// ---- the library menu and browsing ----

static void test_library_menu_opens_the_lists_and_back_returns(void)
{
    small_library();
    command("ui show library");
    ASSERT_AT(1, 8);
    ASSERT_ROW(0, "Folders");
    turn(2);
    push();
    ASSERT_AT(1, 4);
    back();
    ASSERT_AT(3, 8);
}

static void test_artist_to_albums_to_tracks_and_back(void)
{
    small_library();
    command("ui show artists");
    ASSERT_ROW(0, "Massive");
    push();
    ASSERT_AT(1, 2);
    turn(1);
    push();
    ASSERT_ROW(0, "Angel");
    back();
    ASSERT_AT(2, 2);
    back();
    ASSERT_AT(1, 3);
}

static void test_folders_drill_down_and_play_only_tracks(void)
{
    small_library();
    command("ui show folders");
    ASSERT_ROW(0, "Music/");
    ASSERT_ROW(1, "Other/");
    ASSERT_ROW(2, "test");
    push();
    ASSERT_ROW(0, "Old/");
    ASSERT_ROW(1, "Angel");
    turn(2);
    push();
    TEST_ASSERT_EQUAL_size_t(2, aka_queue_length());
    TEST_ASSERT_EQUAL_STRING("/Music/a2.flac", queued(0));
    back();
    ASSERT_AT(1, 3);
}

static void test_genres_are_listed(void)
{
    small_library();
    command("ui show genres");
    ASSERT_ROW(0, "Rock");
    push();
    toast_gone();
    ASSERT_AT(1, 1);
}

// ---- playlists ----

static void test_create_add_remove_rename_delete_a_playlist(void)
{
    small_library();
    command("ui show playlists");
    ASSERT_ROW(0, "+New playlist");
    push();
    ASSERT_TYPED("Playlist 1"); // what OK would take
    push(); // OK: the default name
    ASSERT_ROW(1, "Playlist 1");

    // Add two tracks from the track menu.
    command("ui show tracks");
    for (int i = 0; i < 2; i++) {
        hold();
        turn(2);
        push();
        turn(1);
        push();
        toast_gone();
        turn(1);
    }
    TEST_ASSERT_EQUAL_STRING("../Music/Old/b1.flac\n../Music/a1.flac\n",
                             test_content("Playlists/Playlist 1.m3u8"));

    command("ui show playlists");
    turn(1);
    push();
    ASSERT_ROW(0, "Safe");
    ASSERT_ROW(1, "Angel");
    hold();
    turn(5); // Remove
    push();
    ASSERT_ROW(0, "Angel");
    TEST_ASSERT_EQUAL_STRING("../Music/a1.flac\n", test_content("Playlists/Playlist 1.m3u8"));
    back();

    hold(); // Rename, Delete
    push();
    ASSERT_TYPED("Playlist 1");
    turn(-1); // DEL
    push();
    turn(-9); // 2
    push();
    turn(10); // OK
    push();
    ASSERT_ROW(1, "Playlist 2");

    turn(1);
    hold();
    turn(1);
    push(); // Delete: asks first
    push();
    ASSERT_AT(1, 1); // only "+New playlist" is left
    TEST_ASSERT_EQUAL_STRING("", test_content("Playlists/Playlist 2.m3u8"));
}

static void test_add_to_a_new_playlist_from_the_menu(void)
{
    small_library();
    command("ui show tracks");
    hold();
    turn(2);
    push(); // Add to playlist
    push(); // New playlist
    turn(1);
    push(); // a
    turn(-1);
    push(); // OK
    TEST_ASSERT_EQUAL_STRING("../Music/Old/b1.flac\n", test_content("Playlists/a.m3u8"));
    toast_gone();
    ASSERT_AT(1, 6);
}

static void test_no_card(void)
{
    test_card_present(false);
    command("ui show favourites");
    TEST_ASSERT_TRUE(shows_message("No card"));
}

#define RUN_CASES()                                                   \
    do {                                                              \
        RUN_TEST(test_empty_library_shows_no_music);                  \
        RUN_TEST(test_albums_list_of_500_tracks);                     \
        RUN_TEST(test_select_plays_the_track_and_queues_the_rest);    \
        RUN_TEST(test_shuffle_still_starts_with_the_chosen_track);    \
        RUN_TEST(test_a_track_whose_file_is_gone_leaves_the_queue_alone); \
        RUN_TEST(test_long_press_opens_the_track_menu);               \
        RUN_TEST(test_menu_queues_next_and_last);                     \
        RUN_TEST(test_menu_play_album_starts_at_its_first_track);     \
        RUN_TEST(test_menu_favourite_on_and_off);                     \
        RUN_TEST(test_favourites_screen_shows_titles_and_plays);      \
        RUN_TEST(test_queue_marks_the_entry_play_would_start_with);   \
        RUN_TEST(test_queue_marks_the_current_entry);                 \
        RUN_TEST(test_queue_long_press_deletes_after_the_popup);      \
        RUN_TEST(test_queue_marks_nothing_it_cannot_know);            \
        RUN_TEST(test_queue_is_read_again_at_a_key);                  \
        RUN_TEST(test_turning_an_unchanged_queue_asks_the_library_once); \
        RUN_TEST(test_a_list_opened_before_the_library_loaded_fills_at_a_key); \
        RUN_TEST(test_empty_queue);                                   \
        RUN_TEST(test_queue_delete_is_refused_when_the_queue_changed); \
        RUN_TEST(test_search_submits_the_typed_text_once);            \
        RUN_TEST(test_search_without_text_or_match);                  \
        RUN_TEST(test_scrolls_through_every_result_in_pages);         \
        RUN_TEST(test_library_menu_opens_the_lists_and_back_returns); \
        RUN_TEST(test_artist_to_albums_to_tracks_and_back);           \
        RUN_TEST(test_folders_drill_down_and_play_only_tracks);       \
        RUN_TEST(test_genres_are_listed);                             \
        RUN_TEST(test_create_add_remove_rename_delete_a_playlist);    \
        RUN_TEST(test_add_to_a_new_playlist_from_the_menu);           \
        RUN_TEST(test_no_card);                                       \
        RUN_TEST(test_the_library_looks_like_the_mock_up);            \
        RUN_TEST(test_the_queue_looks_like_the_mock_up);              \
        RUN_TEST(test_a_track_of_an_hour_shows_its_hours);            \
        RUN_TEST(test_the_picker_writes_what_has_no_letter);          \
    } while (0)
