// The screen "lyrics": the three lines, unsynced scrolling, "No lyrics", MX4.
#include <string.h>

#include "fake_lyrics.h"
#include "fake_ui.h"
#include "unity.h"

#define DURATION_MS 100000
#define DELAY_MS AKA_LYRICS_OUTPUT_DELAY_MS

static const char LRC[] = "[00:02.00]Line 1\n[00:04.00]Line 2\n[00:06.00]Line 3\n"
                          "[00:08.00]Line 4\n[00:10.00]A line that is too wide\n";

void setUp(void)
{
    fake_lyrics_reset();
    fake_ui_start();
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

// Fails unless `text` is shown from (x, y) on. The last row of a small cell is
// blank and may be shared with the row below.
static void assert_text(int x, int y, aka_lcd_font_t font, const char *text)
{
    aka_lcd_fb_t expected;
    aka_fb_clear(&expected);
    aka_fb_text(&expected, x, y, font, text);
    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    const int width = aka_ui_chars(text) * aka_ui_cell_width(font);
    const int rows = font == AKA_LCD_FONT_4X6 ? 5 : 8;
    for (int row = y; row >= 0 && row < y + rows && row < AKA_LCD_HEIGHT; row++) {
        for (int column = x; column < x + width && column < AKA_LCD_WIDTH; column++) {
            TEST_ASSERT_EQUAL_MESSAGE(aka_fb_get(&expected, column, row),
                                      aka_fb_get(&shown, column, row), text);
        }
    }
}

static void test_the_line_before_the_current_one_and_the_next(void)
{
    play("song.flac", 6000 + DELAY_MS);
    show();

    assert_text(0, 8, AKA_LCD_FONT_4X6, "Line 2");
    assert_text(0, 20, AKA_LCD_FONT_6X8, "Line 3");
    assert_text(0, 34, AKA_LCD_FONT_4X6, "Line 4");
}

static void test_the_lines_follow_the_position_and_seeks(void)
{
    play("song.flac", 6000 + DELAY_MS);
    show();

    seek(8000);
    assert_text(0, 20, AKA_LCD_FONT_6X8, "Line 4");

    seek(4000);
    assert_text(0, 20, AKA_LCD_FONT_6X8, "Line 2");
    assert_text(0, 8, AKA_LCD_FONT_4X6, "Line 1");
}

static void test_before_the_first_line_only_the_next_one_shows(void)
{
    play("song.flac", 0);
    show();

    TEST_ASSERT_EQUAL_INT(0, fake_ui_pixels(0, 0, AKA_LCD_WIDTH, 34));
    assert_text(0, 34, AKA_LCD_FONT_4X6, "Line 1");
}

static void test_a_wide_current_line_scrolls(void)
{
    play("song.flac", 10000 + DELAY_MS);
    show();
    char before[FAKE_DUMP_BYTES];
    fake_ui_dump(before);
    assert_text(0, 20, AKA_LCD_FONT_6X8, "A line that is");

    fake_ui_advance(2000);

    char after[FAKE_DUMP_BYTES];
    fake_ui_dump(after);
    TEST_ASSERT_TRUE(strcmp(before, after) != 0);
}

static void test_unsynced_lyrics_move_up_as_the_track_goes_on(void)
{
    static const char text[] = "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n";
    fake_lyrics_file("plain.lrc", text, strlen(text));
    play("plain.flac", 0);
    show();
    assert_text(0, 0, AKA_LCD_FONT_6X8, "one ");
    assert_text(0, 40, AKA_LCD_FONT_6X8, "six ");

    // Ten rows of 8 on 48 lines: 32 pixels to go, half of them half way.
    seek(DURATION_MS / 2);
    assert_text(0, 0, AKA_LCD_FONT_6X8, "three");
    seek(DURATION_MS);
    assert_text(0, 0, AKA_LCD_FONT_6X8, "five ");
    assert_text(0, 40, AKA_LCD_FONT_6X8, "ten ");
}

static void test_no_lyrics(void)
{
    play("other.flac", 1000);
    show();

    assert_text(15, 20, AKA_LCD_FONT_6X8, "No lyrics");
}

static void test_nothing_playing_says_no_lyrics(void)
{
    show();

    assert_text(15, 20, AKA_LCD_FONT_6X8, "No lyrics");
}

static void test_a_click_of_mx4_goes_back(void)
{
    show();

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL_STRING("lyrics", top());
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_a_press_alone_goes_back_after_a_moment(void)
{
    show();

    fake_ui_key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    run(700);
    TEST_ASSERT_EQUAL_STRING("lyrics", top());
    run(150);
    TEST_ASSERT_EQUAL_STRING("home", top());
}

static void test_a_held_mx4_stays(void)
{
    show();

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
    RUN_TEST(test_unsynced_lyrics_move_up_as_the_track_goes_on);
    RUN_TEST(test_no_lyrics);
    RUN_TEST(test_nothing_playing_says_no_lyrics);
    RUN_TEST(test_a_click_of_mx4_goes_back);
    RUN_TEST(test_a_press_alone_goes_back_after_a_moment);
    RUN_TEST(test_a_held_mx4_stays);
    RUN_TEST(test_it_is_in_the_main_menu);
    return UNITY_END();
}
