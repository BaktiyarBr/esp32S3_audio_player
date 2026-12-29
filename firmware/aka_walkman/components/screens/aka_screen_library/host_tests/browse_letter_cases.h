// The cases of test_browse.c for letter mode (ticket 057).
#pragma once

#define FAST_MS 50  // between the steps of a fast spin
#define SLOW_MS 300 // between steps that move by rows
#define END_MS 600  // without a step, letter mode ends

#define ASSERT_LETTER(expected)                            \
    do {                                                   \
        TEST_ASSERT_EQUAL(LOOK_SPY_LETTER, look_spy.kind); \
        TEST_ASSERT_EQUAL_STRING(expected, look_spy.text); \
    } while (0)

// `count` steps of one click each, `apart_ms` after one another and after what
// was before.
static void spin(int count, int direction, uint32_t apart_ms)
{
    for (int i = 0; i < count; i++) {
        fake_ui_advance(apart_ms);
        turn(direction);
    }
}

static void add_artist(const char *artist)
{
    static int serial;
    const int at = serial++;
    char file[16];
    snprintf(file, sizeof(file), "%d.mp3", at);
    const aka_lib_entry_t entry = {.folder = "",
                                   .file = file,
                                   .title = "Title",
                                   .artist = artist,
                                   .album = artist,
                                   .album_artist = artist,
                                   .genre = "Rock"};
    TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &entry));
}

// 200 artists: "10cc", ten of every letter from A on (the last one with eight)
// and "Ólafur", which is the last of the Os.
static void many_artists(void)
{
    add_artist("10cc");
    add_artist("\xc3\x93lafur"); // Ólafur
    for (int i = 0; i < 198; i++) {
        char name[16];
        snprintf(name, sizeof(name), "%c-band %d", 'A' + i / 10, i % 10);
        add_artist(name);
    }
    load_library();
    command("ui show artists");
    ASSERT_AT(1, 200);
}

#define OLAFUR_ROW 151 // 10cc, A to O with ten each, then Ólafur
#define ROW_OF(letter) (1 + 10 * ((letter) - 'A') + ((letter) > 'O' ? 1 : 0))

// ---- eval E-1: letter mode ----

static void test_three_fast_steps_move_three_rows(void)
{
    many_artists();
    spin(3, 1, FAST_MS);

    ASSERT_AT(4, 200);
}

static void test_a_fast_spin_goes_from_letter_to_letter(void)
{
    many_artists();
    spin(4, 1, FAST_MS);
    ASSERT_LETTER("A"); // of the row three further
    spin(1, 1, FAST_MS);
    ASSERT_LETTER("B");
    spin(1, 1, FAST_MS);
    ASSERT_LETTER("C");

    fake_ui_advance(END_MS - 1);
    ASSERT_LETTER("C");
    fake_ui_advance(1);

    ASSERT_AT(ROW_OF('C') + 1, 200); // the first C, chosen and not opened
    ASSERT_ROW(ROW_OF('C'), "C-band 0");
}

static void test_a_push_ends_letter_mode_and_opens_nothing(void)
{
    many_artists();
    spin(6, 1, FAST_MS);
    push();

    ASSERT_AT(ROW_OF('C') + 1, 200);
    push(); // and the next one opens the row
    ASSERT_AT(1, 1);
    ASSERT_ROW(0, "C-band 0");
}

// Ended before any letter step, the row is the first of the letter shown.
static void test_ending_at_once_chooses_the_first_of_the_letter(void)
{
    many_artists();
    spin(4, 1, FAST_MS);
    push();

    ASSERT_AT(ROW_OF('A') + 1, 200);
}

static void test_a_held_push_ends_letter_mode_and_opens_no_menu(void)
{
    many_artists();
    spin(5, 1, FAST_MS);
    hold();

    ASSERT_AT(ROW_OF('B') + 1, 200);
}

// The knob's push comes when it is let go, after the letter may have left.
static void test_a_push_let_go_just_after_the_letter_left_opens_nothing(void)
{
    many_artists();
    spin(6, 1, FAST_MS);
    fake_ui_advance(END_MS + 100);
    push();
    ASSERT_AT(ROW_OF('C') + 1, 200);

    spin(4, 1, SLOW_MS);
    spin(4, 1, FAST_MS);
    fake_ui_advance(END_MS + 600);
    hold(); // held 0.7 s or more: it began while the letter was there
    TEST_ASSERT_EQUAL(LOOK_SPY_ROWS, look_spy.kind);
    TEST_ASSERT_EQUAL_INT(200, look_spy.count);
}

static void test_a_later_push_opens_the_row(void)
{
    many_artists();
    spin(6, 1, FAST_MS);
    fake_ui_advance(END_MS + 300);
    push();

    ASSERT_AT(1, 1);
    ASSERT_ROW(0, "C-band 0");
}

static void test_accents_are_the_base_letter_and_digits_a_hash(void)
{
    many_artists();
    turn(OLAFUR_ROW); // one click of the knob, however far it counts
    ASSERT_AT(OLAFUR_ROW + 1, 200);
    ASSERT_ROW(OLAFUR_ROW, "\xc3\x93lafur");
    spin(4, -1, FAST_MS);
    ASSERT_LETTER("O");
    push();

    turn(-200);
    ASSERT_ROW(0, "10cc");
    spin(4, 1, SLOW_MS);
    spin(4, -1, FAST_MS);
    ASSERT_LETTER("A");
    spin(1, -1, FAST_MS);
    ASSERT_LETTER("#");
    fake_ui_advance(END_MS);
    ASSERT_AT(1, 200);
}

static void test_slow_steps_move_by_rows(void)
{
    many_artists();
    spin(3, 1, SLOW_MS);
    spin(8, 1, 90); // four of these take 270 ms

    ASSERT_AT(12, 200);
}

static void test_a_turn_back_starts_the_count_again(void)
{
    many_artists();
    turn(100);
    fake_ui_advance(SLOW_MS);
    spin(3, 1, FAST_MS);
    spin(3, -1, FAST_MS);

    ASSERT_AT(101, 200);
}

static void test_after_the_end_a_spin_starts_from_nothing(void)
{
    many_artists();
    spin(4, 1, FAST_MS);
    fake_ui_advance(END_MS);
    ASSERT_AT(2, 200); // the first A
    spin(3, 1, FAST_MS);

    ASSERT_AT(5, 200);
}

static void test_leaving_the_list_ends_letter_mode(void)
{
    many_artists();
    spin(4, 1, FAST_MS);
    command("ui show demo");
    command("ui show artists");

    ASSERT_AT(2, 200);
}

static void test_the_letter_fills_the_screen_in_both_looks(void)
{
    many_artists();
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        fake_ui_pump();
        spin(4, 1, SLOW_MS);
        spin(4, 1, FAST_MS);
        TEST_ASSERT_EQUAL(LOOK_SPY_LETTER, look_spy.kind);
        // Black all over in Loud type, a framed card in Cassette.
        const int pixels = fake_ui_pixels(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT);
        TEST_ASSERT_TRUE(look == AKA_LOOK_LOUD ? pixels > 2500 : pixels > 250 && pixels < 1500);
        fake_ui_advance(END_MS);
        TEST_ASSERT_EQUAL(LOOK_SPY_ROWS, look_spy.kind);
    }
}

// ---- eval E-6: no letter mode, and the ends ----

static void test_a_queue_moves_row_by_row(void)
{
    small_library();
    for (int i = 0; i < 14; i++) {
        queue_file("Music/a1.flac");
    }
    command("ui show queue");
    spin(6, 1, FAST_MS);

    ASSERT_AT(7, 14);
}

static void test_a_list_of_8_moves_row_by_row(void)
{
    for (int i = 0; i < 8; i++) {
        char name[8];
        snprintf(name, sizeof(name), "%c", 'a' + i);
        add_artist(name);
    }
    load_library();
    command("ui show artists");
    spin(6, 1, FAST_MS);

    ASSERT_AT(7, 8);
}

static void test_a_list_of_12_has_letters(void)
{
    for (int i = 0; i < 12; i++) {
        char name[8];
        snprintf(name, sizeof(name), "%c", 'a' + i);
        add_artist(name);
    }
    load_library();
    command("ui show artists");
    spin(5, 1, FAST_MS);

    ASSERT_LETTER("E");
}

static void test_at_the_last_and_first_letter_it_stays(void)
{
    many_artists(); // the last letter is T, with eight artists
    turn(191);
    fake_ui_advance(SLOW_MS);
    spin(4, 1, FAST_MS);
    ASSERT_LETTER("T");
    spin(2, 1, FAST_MS);
    ASSERT_LETTER("T");
    fake_ui_advance(END_MS);
    ASSERT_AT(ROW_OF('T') + 1, 200); // the first of the last letter

    turn(-200);
    spin(4, 1, SLOW_MS);
    spin(6, -1, FAST_MS);
    ASSERT_LETTER("#");
    spin(2, -1, FAST_MS);
    ASSERT_LETTER("#");
    fake_ui_advance(END_MS);
    ASSERT_AT(1, 200);
}

// ---- the other lists ----

// Six tracks each of the albums "Abbey", "Blue" and "Cars".
static void eighteen_tracks(void)
{
    static const char *const ALBUMS[] = {"Abbey", "Blue", "Cars"};
    for (int i = 0; i < 18; i++) {
        char file[16];
        char title[16];
        snprintf(file, sizeof(file), "%d.mp3", i);
        snprintf(title, sizeof(title), "%d", i % 6 + 1);
        add_track("", file, title, "A", ALBUMS[i / 6], (uint16_t)(i % 6 + 1));
    }
    load_library();
    command("ui show tracks");
}

static void test_tracks_jump_by_the_letter_of_their_album(void)
{
    eighteen_tracks();
    spin(5, 1, FAST_MS);
    ASSERT_LETTER("B");
    push();

    ASSERT_AT(7, 18);
    TEST_ASSERT_EQUAL_INT(0, player.starts);
}

// Among tracks a long push opens the menu of one, unless it ends letter mode.
static void test_a_long_push_for_letter_mode_opens_no_track_menu(void)
{
    eighteen_tracks();
    spin(5, 1, FAST_MS);
    hold();
    ASSERT_AT(7, 18);

    spin(4, 1, FAST_MS);
    fake_ui_advance(END_MS + 600); // let go after the letter left
    hold();
    ASSERT_AT(7, 18);

    fake_ui_advance(END_MS);
    hold();
    TEST_ASSERT_TRUE(look_spy.count != 18); // the menu
}

static void test_the_albums_of_an_artist_and_the_genres_have_letters(void)
{
    for (int i = 0; i < 14; i++) {
        char file[16];
        char name[8];
        snprintf(file, sizeof(file), "%d.mp3", i);
        snprintf(name, sizeof(name), "%c", 'a' + i);
        const aka_lib_entry_t entry = {.folder = "",
                                       .file = file,
                                       .title = "Title",
                                       .artist = "Solo",
                                       .album = name,
                                       .album_artist = "Solo",
                                       .genre = name};
        TEST_ASSERT_EQUAL_INT(ESP_OK, aka_lib_builder_add(builder, &entry));
    }
    load_library();
    command("ui show artists");
    push();
    ASSERT_AT(1, 14);
    spin(5, 1, FAST_MS);
    ASSERT_LETTER("E");

    command("ui show genres");
    spin(5, 1, FAST_MS);
    ASSERT_LETTER("E");
    command("ui show albums");
    spin(5, 1, FAST_MS);
    ASSERT_LETTER("E");
}

// ---- eval E-2: a letter step with 5,000 tracks ----

static void test_a_letter_step_with_5000_tracks_reads_the_index_twice(void)
{
    // 500 albums of ten tracks, twenty of them for every letter but the last.
    for (int i = 0; i < 5000; i++) {
        char folder[16];
        char file[16];
        char album[16];
        snprintf(folder, sizeof(folder), "lib/%03d", i / 100);
        snprintf(file, sizeof(file), "t%05d.mp3", i);
        snprintf(album, sizeof(album), "%c-%03d", 'A' + i / 200, i / 10);
        add_track(folder, file, "Song", "Artist", album, (uint16_t)(i % 10 + 1));
    }
    load_library();
    command("ui show tracks");
    spin(4, 1, FAST_MS);
    ASSERT_LETTER("A");
    queries.calls = 0;

    spin(1, 1, FAST_MS);

    ASSERT_LETTER("B");
    TEST_ASSERT_TRUE(queries.calls <= 2); // the letter and the page of its rows
    push();
    ASSERT_AT(201, 5000);
}

#define RUN_LETTER_CASES()                                                \
    do {                                                                  \
        RUN_TEST(test_three_fast_steps_move_three_rows);                  \
        RUN_TEST(test_a_fast_spin_goes_from_letter_to_letter);            \
        RUN_TEST(test_a_push_ends_letter_mode_and_opens_nothing);         \
        RUN_TEST(test_a_held_push_ends_letter_mode_and_opens_no_menu);    \
        RUN_TEST(test_ending_at_once_chooses_the_first_of_the_letter);    \
        RUN_TEST(test_a_push_let_go_just_after_the_letter_left_opens_nothing); \
        RUN_TEST(test_a_later_push_opens_the_row);                        \
        RUN_TEST(test_accents_are_the_base_letter_and_digits_a_hash);     \
        RUN_TEST(test_slow_steps_move_by_rows);                           \
        RUN_TEST(test_a_turn_back_starts_the_count_again);                \
        RUN_TEST(test_after_the_end_a_spin_starts_from_nothing);          \
        RUN_TEST(test_leaving_the_list_ends_letter_mode);                 \
        RUN_TEST(test_the_letter_fills_the_screen_in_both_looks);         \
        RUN_TEST(test_a_queue_moves_row_by_row);                          \
        RUN_TEST(test_a_list_of_8_moves_row_by_row);                      \
        RUN_TEST(test_a_list_of_12_has_letters);                          \
        RUN_TEST(test_at_the_last_and_first_letter_it_stays);             \
        RUN_TEST(test_tracks_jump_by_the_letter_of_their_album);          \
        RUN_TEST(test_a_long_push_for_letter_mode_opens_no_track_menu);   \
        RUN_TEST(test_the_albums_of_an_artist_and_the_genres_have_letters); \
        RUN_TEST(test_a_letter_step_with_5000_tracks_reads_the_index_twice); \
    } while (0)
