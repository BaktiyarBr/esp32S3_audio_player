// The screen "lyrics": the three lines, unsynced scrolling, "No lyrics", MX4.
#include <string.h>

#include "fake_lyrics.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

#define DURATION_MS 100000
#define DELAY_MS AKA_LYRICS_OUTPUT_DELAY_MS

static const char LRC[] = "[00:02.00]Line 1\n[00:04.00]Line 2\n[00:06.00]Line 3\n"
                          "[00:08.00]Line 4\n[00:10.00]A line that is too wide\n";

void setUp(void)
{
    fake_lyrics_reset();
    fake_ui_start();
    aka_look_set(AKA_LOOK_CASSETTE);
    fake_lyrics_file("song.lrc", LRC, strlen(LRC));
}

void tearDown(void)
{
    // The screen is left, so that it stops watching.
    (void)aka_ui_show("home");
    fake_ui_pump();
}

// A round of the lyrics task, then of the UI task.
static void run(uint32_t ms)
{
    fake_lyrics.now_ms += ms;
    (void)aka_lyrics_step(fake_lyrics.now_ms);
    fake_ui_pump();
}

static void show(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("lyrics"));
    fake_ui_pump();
    run(30);
}

static void play(const char *path, uint32_t position_ms)
{
    fake_lyrics_play(path, position_ms, DURATION_MS);
    aka_lyrics_changed(true);
    run(10);
}

static void seek(uint32_t position_ms)
{
    fake_lyrics.session.position_ms = position_ms + DELAY_MS;
    run(30);
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

// The three places of the Cassette look, between its two lines.
#define PREVIOUS_Y 6
#define CURRENT_Y 21
#define NEXT_Y 39

// Fails unless `text` is at `y`, in the middle, in the bold type for the
// current line and the mini one else.
static void assert_line(int y, const char *text)
{
    const bool bold = y == CURRENT_Y;
    const int width = bold ? aka_type_bold_width(text) : aka_type_mini_width(text);
    const int x = width > 80 ? 2 : 2 + (80 - width + 1) / 2;
    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    aka_lcd_clear();
    const aka_area_t before = aka_type_clip((aka_area_t){2, y - 3, 80, 12});
    if (bold) {
        aka_type_bold(text, x, y, AKA_INK_DARK);
    } else {
        aka_type_mini(text, x, y, AKA_INK_DARK);
    }
    (void)aka_type_clip(before);
    aka_lcd_fb_t expected;
    aka_lcd_snapshot(&expected);
    for (int row = y; row < y + (bold ? 7 : 5); row++) {
        for (int column = 0; column < AKA_LCD_WIDTH; column++) {
            TEST_ASSERT_EQUAL_MESSAGE(aka_fb_get(&expected, column, row),
                                      aka_fb_get(&shown, column, row), text);
        }
    }
    // Back to what was on the screen.
    aka_lcd_clear();
    for (int row = 0; row < AKA_LCD_HEIGHT; row++) {
        for (int column = 0; column < AKA_LCD_WIDTH; column++) {
            if (aka_fb_get(&shown, column, row)) {
                aka_type_rect(column, row, 1, 1, AKA_INK_DARK);
            }
        }
    }
}

static void test_the_line_before_the_current_one_and_the_next(void)
{
    play("song.flac", 6000 + DELAY_MS);
    show();

    assert_line(PREVIOUS_Y, "Line 2");
    assert_line(CURRENT_Y, "Line 3");
    assert_line(NEXT_Y, "Line 4");
}

static void test_the_lines_follow_the_position_and_seeks(void)
{
    play("song.flac", 6000 + DELAY_MS);
    show();

    seek(8000);
    assert_line(CURRENT_Y, "Line 4");

    seek(4000);
    assert_line(CURRENT_Y, "Line 2");
    assert_line(PREVIOUS_Y, "Line 1");
}

static void test_before_the_first_line_only_the_next_one_shows(void)
{
    play("song.flac", 0);
    show();

    TEST_ASSERT_EQUAL_INT(0, fake_ui_pixels(0, 0, AKA_LCD_WIDTH, 15));
    TEST_ASSERT_EQUAL_INT(0, fake_ui_pixels(0, 16, AKA_LCD_WIDTH, 33));
    assert_line(NEXT_Y, "Line 1");
}

static void test_a_wide_current_line_scrolls(void)
{
    play("song.flac", 10000 + DELAY_MS);
    show();
    char before[FAKE_DUMP_BYTES];
    fake_ui_dump(before);

    fake_ui_advance(2000);

    char after[FAKE_DUMP_BYTES];
    fake_ui_dump(after);
    TEST_ASSERT_TRUE(strcmp(before, after) != 0);
}

static void test_the_loud_look_shows_the_current_line_as_a_poster(void)
{
    play("song.flac", 6000 + DELAY_MS);
    aka_look_set(AKA_LOOK_LOUD);
    show();

    TEST_ASSERT_TRUE(look_spy_drew("Line 3"));
    TEST_ASSERT_FALSE(look_spy_drew("Line 2"));
}

// ticket 056, E-2
static void test_the_lyrics_look_like_the_mock_up(void)
{
    static const char text[] = "[00:00.00]First sample line\n[00:03.00]The line being sung\n"
                               "[00:06.00]Next line goes here\n[00:09.00]And one more line\n";
    static const char *const LOOKS[] = {"tape", "type"};
    fake_lyrics_file("mock.lrc", text, strlen(text));
    play("mock.flac", 3000 + DELAY_MS);
    show();
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        fake_ui_pump();
        // The mock-up's picture is from before the line has scrolled.
        char path[64];
        snprintf(path, sizeof(path), "screens/%s_lyrics.txt", LOOKS[look]);
        fake_ui_assert_close(path, 40);
    }
}

static void test_unsynced_lyrics_move_up_as_the_track_goes_on(void)
{
    static const char text[] = "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n";
    fake_lyrics_file("plain.lrc", text, strlen(text));
    play("plain.flac", 0);
    show();
    TEST_ASSERT_TRUE(look_spy_drew("one"));
    TEST_ASSERT_TRUE(look_spy_drew("six"));

    // Ten rows of 8 on 48 lines: 32 pixels to go, half of them half way.
    seek(DURATION_MS / 2);
    TEST_ASSERT_FALSE(look_spy_drew("two"));
    TEST_ASSERT_TRUE(look_spy_drew("three"));
    seek(DURATION_MS);
    TEST_ASSERT_FALSE(look_spy_drew("four"));
    TEST_ASSERT_TRUE(look_spy_drew("five"));
    TEST_ASSERT_TRUE(look_spy_drew("ten"));
}

static void test_no_lyrics(void)
{
    play("other.flac", 1000);
    show();

    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("No lyrics", look_spy.text);
}

static void test_nothing_playing_says_no_lyrics(void)
{
    show();

    TEST_ASSERT_EQUAL_STRING("No lyrics", look_spy.text);
}

// From the menu, so that going back twice would show.
static void show_from_the_menu(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("menu"));
    fake_ui_pump();
    show();
}

static void test_a_click_of_mx4_goes_back_one_screen(void)
{
    show_from_the_menu();

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    run(100);
    TEST_ASSERT_EQUAL_STRING("lyrics", top());
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    run(2000);

    TEST_ASSERT_EQUAL_STRING("menu", top());
}

static void test_a_held_mx4_stays(void)
{
    show_from_the_menu();

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    run(700);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_LONG, 0);
    run(2000);
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL_STRING("lyrics", top());
}

static void test_it_is_in_the_main_menu(void)
{
    const aka_menu_item_t *items[AKA_UI_MENU_MAX];
    const int count = aka_menu_items(items, AKA_UI_MENU_MAX);
    bool listed = false;
    for (int i = 0; i < count; i++) {
        listed = listed
                 || (strcmp(items[i]->title, "Lyrics") == 0
                     && strcmp(items[i]->screen, "lyrics") == 0);
    }
    TEST_ASSERT_TRUE(listed);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_line_before_the_current_one_and_the_next);
    RUN_TEST(test_the_lines_follow_the_position_and_seeks);
    RUN_TEST(test_before_the_first_line_only_the_next_one_shows);
    RUN_TEST(test_a_wide_current_line_scrolls);
    RUN_TEST(test_the_loud_look_shows_the_current_line_as_a_poster);
    RUN_TEST(test_the_lyrics_look_like_the_mock_up);
    RUN_TEST(test_unsynced_lyrics_move_up_as_the_track_goes_on);
    RUN_TEST(test_no_lyrics);
    RUN_TEST(test_nothing_playing_says_no_lyrics);
    RUN_TEST(test_a_click_of_mx4_goes_back_one_screen);
    RUN_TEST(test_a_held_mx4_stays);
    RUN_TEST(test_it_is_in_the_main_menu);
    return UNITY_END();
}
