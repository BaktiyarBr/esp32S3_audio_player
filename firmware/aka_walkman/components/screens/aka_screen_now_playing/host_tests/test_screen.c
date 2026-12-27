// The screen "now" on the UI framework: both layouts, idle, keys and redraws.
#include <string.h>

#include "fake_np.h"
#include "fake_port.h"
#include "fake_ui.h"
#include "unity.h"

#define SONG "/sdcard/test/tag_vorbis.flac"

void setUp(void)
{
    fake_np_reset();
    aka_np_screen_reset();
    fake_ui_start();
}

void tearDown(void) {}

static void redraw(void)
{
    aka_ui_redraw();
    fake_ui_pump();
}

static void show_now(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show(AKA_NP_SCREEN));
    fake_ui_pump();
}

static void key(aka_key_id_t id, aka_key_action_t action, int value)
{
    fake_ui_key(id, action, value);
}

static void long_push(void)
{
    key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
}

// The tagged fixture, 92 s into its 120 s, its tags read.
static void play_song(void)
{
    fake_np_playing("tag_vorbis", "FLAC 16/44.1", 92000, 120000);
    snprintf(fake_np.tags.title, sizeof(fake_np.tags.title), "Test Title");
    snprintf(fake_np.tags.artist, sizeof(fake_np.tags.artist), "Test Artist");
    snprintf(fake_np.tags.album, sizeof(fake_np.tags.album), "Test Album");
    fake_np.cover.source = AKA_TAGS_COVER_EMBEDDED;
    for (size_t i = 0; i < sizeof(fake_np.cover.bits); i++) {
        fake_np.cover.bits[i] = (uint8_t)(i * 37 + 11);
    }
    aka_np_media_playing(SONG, 0);
    aka_np_media_serve();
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
    const int width = (int)aka_ui_chars(text) * aka_ui_cell_width(font);
    const int rows = font == AKA_LCD_FONT_4X6 ? 5 : 8;
    for (int row = y; row < y + rows && row < AKA_LCD_HEIGHT; row++) {
        for (int column = x; column < x + width && column < AKA_LCD_WIDTH; column++) {
            TEST_ASSERT_EQUAL_MESSAGE(aka_fb_get(&expected, column, row),
                                      aka_fb_get(&shown, column, row), text);
        }
    }
}

static void test_text_layout(void)
{
    play_song();

    show_now();

    assert_text(0, 0, AKA_LCD_FONT_6X8, "FLAC 16/44 76%");
    assert_text(0, 8, AKA_LCD_FONT_6X8, "Test Title    ");
    assert_text(0, 16, AKA_LCD_FONT_6X8, "Test Artist   ");
    assert_text(0, 24, AKA_LCD_FONT_6X8, "[========>--] ");
    assert_text(0, 32, AKA_LCD_FONT_6X8, "1:32      2:00");
    assert_text(0, 40, AKA_LCD_FONT_6X8, "|<  ||  >| V30");
    fake_ui_assert_golden("now_text.txt");
}

static void test_dense_layout_with_cover(void)
{
    play_song();
    show_now();

    long_push();

    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    for (int y = 0; y < AKA_TAGS_COVER_SIDE; y++) {
        for (int x = 0; x < AKA_TAGS_COVER_SIDE; x++) {
            const bool set = fake_np.cover.bits[y * 4 + x / 8] & (0x80 >> (x % 8));
            TEST_ASSERT_EQUAL(set, aka_fb_get(&shown, x, y));
        }
    }
    assert_text(36, 0, AKA_LCD_FONT_4X6, "Test Title");
    assert_text(36, 6, AKA_LCD_FONT_4X6, "Test Artist");
    assert_text(36, 12, AKA_LCD_FONT_4X6, "Test Album");
    assert_text(36, 18, AKA_LCD_FONT_4X6, "FLAC 16/44");
    assert_text(46, 25, AKA_LCD_FONT_4X6, "76%");
    assert_text(0, 32, AKA_LCD_FONT_4X6, "[==============>----]");
    assert_text(0, 37, AKA_LCD_FONT_4X6, "1:32");
    assert_text(64, 37, AKA_LCD_FONT_4X6, "-0:28");
    assert_text(0, 43, AKA_LCD_FONT_4X6, " |<   ||   >|  V30");
    fake_ui_assert_golden("now_dense.txt");
}

static void test_holding_the_knob_switches_both_ways_and_is_kept(void)
{
    play_song();
    show_now();

    long_push();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("demo"));
    fake_ui_pump();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    fake_ui_pump();
    assert_text(36, 0, AKA_LCD_FONT_4X6, "Test Title");

    long_push();
    assert_text(0, 8, AKA_LCD_FONT_6X8, "Test Title");
}

static void test_the_session_cover_and_the_placeholder(void)
{
    fake_np_playing("Stream", "AAC 16/44.1", 1000, 0);
    snprintf(fake_np.session.source, sizeof(fake_np.session.source), "airplay");
    show_now();
    long_push();
    TEST_ASSERT_TRUE(fake_ui_pixels(8, 8, 24, 24) > 0); // the note in its frame
    TEST_ASSERT_TRUE(fake_ui_pixels(0, 0, 32, 1) == 32);

    fake_np.session.has_cover = true;
    memset(fake_np.session.cover, 0xFF, sizeof(fake_np.session.cover));
    redraw();

    TEST_ASSERT_EQUAL(32 * 32, fake_ui_pixels(0, 0, 32, 32));
}

static void test_non_latin_letters_without_a_glyph_are_boxes(void)
{
    fake_np_playing("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e", "MP3 16/44.1", 0, 1000);

    show_now();

    // U+0001 has no glyph either: the same box, three times, and nothing else.
    assert_text(0, 8, AKA_LCD_FONT_6X8, "\x01\x01\x01           ");
}

static void test_a_long_title_scrolls_and_starts_again_for_the_next(void)
{
    fake_np_playing("A title that does not fit the row", "MP3 16/44.1", 0, 1000);
    show_now();
    assert_text(0, 8, AKA_LCD_FONT_6X8, "A title that d");

    fake_ui_advance(AKA_UI_MARQUEE_PAUSE_MS + 12 * AKA_UI_MARQUEE_STEP_MS);
    assert_text(0, 8, AKA_LCD_FONT_6X8, "title that doe");

    fake_np_playing("Another title that does not fit", "MP3 16/44.1", 0, 1000);
    redraw();
    assert_text(0, 8, AKA_LCD_FONT_6X8, "Another title ");
}

static void test_nothing_plays(void)
{
    fake_np.queue_length = 12;

    show_now();

    assert_text(18, 16, AKA_LCD_FONT_6X8, "No track");
    assert_text(15, 24, AKA_LCD_FONT_6X8, "Queue: 12");
    assert_text(66, 0, AKA_LCD_FONT_6X8, "76%");
    assert_text(0, 40, AKA_LCD_FONT_6X8, "|<   >  >| V30");

    long_push(); // the same in the dense layout
    assert_text(18, 16, AKA_LCD_FONT_6X8, "No track");
}

static void test_paused_shows_play(void)
{
    play_song();
    fake_np.session.state = AKA_SESSION_PAUSED;

    show_now();

    assert_text(0, 40, AKA_LCD_FONT_6X8, "|<   >  >| V30");
}

static void test_full_volume_is_vmax(void)
{
    play_song();
    fake_np.volume = 100;

    show_now();
    assert_text(0, 40, AKA_LCD_FONT_6X8, "|<  ||  >|VMAX");

    long_push();
    assert_text(0, 43, AKA_LCD_FONT_4X6, " |<   ||   >| VMAX");
}

static void test_the_battery_makes_room_for_a_long_format(void)
{
    fake_np_playing("Hi-res", "FLAC 24/192", 0, 1000);
    show_now();
    assert_text(0, 0, AKA_LCD_FONT_6X8, "FLAC 24/192   ");

    fake_np_playing("Hi-res", "FLAC 24/96", 0, 1000);
    redraw();
    assert_text(0, 0, AKA_LCD_FONT_6X8, "FLAC 24/96 76%");

    fake_np.power.soc_percent = AKA_SOC_UNKNOWN;
    redraw();
    assert_text(0, 0, AKA_LCD_FONT_6X8, "FLAC 24/96    ");
}

static void test_an_unknown_length(void)
{
    fake_np_playing("Radio", "MP3 16/44.1", 65000, 0);

    show_now();

    assert_text(0, 24, AKA_LCD_FONT_6X8, "[-----------]");
    assert_text(0, 32, AKA_LCD_FONT_6X8, "1:05     --:--");
}

static void assert_command(int index, aka_session_cmd_t cmd, int32_t value)
{
    TEST_ASSERT_TRUE(fake_np.command_count > index);
    TEST_ASSERT_EQUAL(cmd, fake_np.commands[index]);
    TEST_ASSERT_EQUAL(value, fake_np.values[index]);
}

static void test_keys_go_to_the_session(void)
{
    play_song();
    show_now();

    key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    key(AKA_KEY_MX3, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX3, AKA_KEY_RELEASE, 0);
    key(AKA_KEY_MX3, AKA_KEY_REPEAT, 0);
    key(AKA_KEY_MX2, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 2);

    assert_command(0, AKA_SESSION_CMD_PLAY_PAUSE, 0);
    assert_command(1, AKA_SESSION_CMD_NEXT, 0);
    assert_command(2, AKA_SESSION_CMD_PREV, 0);
    assert_command(3, AKA_SESSION_CMD_PLAY_PAUSE, 0);
    assert_command(4, AKA_SESSION_CMD_VOLUME, 32);
    TEST_ASSERT_EQUAL(5, fake_np.command_count);
    assert_text(0, 40, AKA_LCD_FONT_6X8, "|<  ||  >| V32");
}

static void test_the_knob_cannot_jump_loud(void)
{
    show_now();

    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1000);
    TEST_ASSERT_EQUAL(30 + AKA_NP_VOLUME_STEP_UP_MAX, fake_np.volume);

    key(AKA_KEY_ENC, AKA_KEY_ROTATE, -1000); // down is free
    TEST_ASSERT_EQUAL(0, fake_np.volume);

    key(AKA_KEY_ENC, AKA_KEY_ROTATE, -1); // nothing to do at the end
    TEST_ASSERT_EQUAL(2, fake_np.command_count);

    fake_np.volume = 99;
    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 4);
    TEST_ASSERT_EQUAL(100, fake_np.volume);
}

static void test_a_failed_command_changes_nothing(void)
{
    show_now();
    fake_np.command_result = ESP_ERR_NOT_ALLOWED;

    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    key(AKA_KEY_MX3, AKA_KEY_PRESS, 0);

    TEST_ASSERT_EQUAL(30, fake_np.volume);
    assert_text(0, 40, AKA_LCD_FONT_6X8, "|<   >  >| V30");
}

static void test_mx4_opens_the_menu_and_back_returns(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_replace(AKA_NP_SCREEN));
    fake_ui_pump();
    TEST_ASSERT_TRUE(fake_np.visible);

    key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("menu", fake_ui.ui.stack[fake_ui.ui.depth - 1]->name);
    TEST_ASSERT_FALSE(fake_np.visible);

    key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING(AKA_NP_SCREEN, fake_ui.ui.stack[fake_ui.ui.depth - 1]->name);
    TEST_ASSERT_TRUE(fake_np.visible);
    TEST_ASSERT_EQUAL(0, fake_np.command_count);
}

static uint32_t signature(void)
{
    static aka_np_view_t view;
    aka_np_view_gather(&view);
    return aka_np_view_signature(&view);
}

static void test_the_signature_changes_with_what_is_shown(void)
{
    play_song();
    const uint32_t first = signature();

    fake_np.session.position_ms = 92999; // the same second
    TEST_ASSERT_EQUAL_UINT32(first, signature());
    fake_np.session.position_ms = 93000;
    const uint32_t later = signature();
    TEST_ASSERT_TRUE(later != first);

    fake_np.volume++;
    const uint32_t louder = signature();
    TEST_ASSERT_TRUE(louder != later);
    fake_np.session.state = AKA_SESSION_PAUSED;
    const uint32_t paused = signature();
    TEST_ASSERT_TRUE(paused != louder);
    fake_np.queue_length++;
    const uint32_t queued = signature();
    TEST_ASSERT_TRUE(queued != paused);
    fake_np.power.soc_percent--;
    TEST_ASSERT_TRUE(signature() != queued);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_text_layout);
    RUN_TEST(test_dense_layout_with_cover);
    RUN_TEST(test_holding_the_knob_switches_both_ways_and_is_kept);
    RUN_TEST(test_the_session_cover_and_the_placeholder);
    RUN_TEST(test_non_latin_letters_without_a_glyph_are_boxes);
    RUN_TEST(test_a_long_title_scrolls_and_starts_again_for_the_next);
    RUN_TEST(test_nothing_plays);
    RUN_TEST(test_paused_shows_play);
    RUN_TEST(test_full_volume_is_vmax);
    RUN_TEST(test_the_battery_makes_room_for_a_long_format);
    RUN_TEST(test_an_unknown_length);
    RUN_TEST(test_keys_go_to_the_session);
    RUN_TEST(test_the_knob_cannot_jump_loud);
    RUN_TEST(test_a_failed_command_changes_nothing);
    RUN_TEST(test_mx4_opens_the_menu_and_back_returns);
    RUN_TEST(test_the_signature_changes_with_what_is_shown);
    return UNITY_END();
}
