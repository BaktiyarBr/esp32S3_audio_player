// The screen "now" on the UI framework: both looks against the mock-up's
// pictures (tests/golden/np/), the card, the volume, keys, missing data and how
// often it is drawn.
#include <stdio.h>
#include <string.h>

#include "aka_look.h"
#include "aka_tape.h"
#include "fake_np.h"
#include "fake_port.h"
#include "fake_ui.h"
#include "unity.h"

#define SONG "/sdcard/test/tag_vorbis.flac"
#define ALLOWED 40      // pixels that may differ from a mock-up picture
#define REEL_ALLOWED 80 // with the reels turned
#define NAME_BYTES 64

typedef struct {
    int number; // in design/lcd/data.js
    const char *title;
    const char *artist;
    const char *album;
    const char *format;
    uint32_t seconds;
} track_t;

static const track_t TRACKS[] = {
    {0, "Teardrop", "Massive Attack", "Mezzanine", "FLAC 24/96", 330},
    {2, "Paranoid Android", "Radiohead", "OK Computer", "FLAC 16/44.1", 387},
    {3, "Группа крови", "Кино", "Группа крови", "MP3 16/44.1", 285},
};

static const char *const LOOKS[] = {[AKA_LOOK_CASSETTE] = "tape", [AKA_LOOK_LOUD] = "type"};

void setUp(void)
{
    fake_np_reset();
    aka_look_set(AKA_LOOK_CASSETTE);
    aka_look_motion_set(AKA_MOTION_AUTO);
    aka_ui_backlight_set(true);
    aka_ui_lock_set(false);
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

static void play(const track_t *track, uint32_t position_s)
{
    fake_np_playing(track->title, track->format, position_s * 1000, track->seconds * 1000);
    snprintf(fake_np.session.artist, sizeof(fake_np.session.artist), "%s", track->artist);
    snprintf(fake_np.session.album, sizeof(fake_np.session.album), "%s", track->album);
}

static void assert_picture(const char *name)
{
    fake_ui_assert_close(name, ALLOWED);
}

// The picture now, to compare a later one with.
static void keep(aka_lcd_fb_t *out)
{
    aka_lcd_snapshot(out);
}

static bool same_as(const aka_lcd_fb_t *kept)
{
    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    return memcmp(kept, &shown, sizeof(shown)) == 0;
}

// ---------------- the pictures of the mock-up ----------------

typedef enum { PLAYING, PAUSED, LOCKED } state_t;

static void check_tracks(aka_look_t look, state_t state, const char *suffix)
{
    for (size_t i = 0; i < sizeof(TRACKS) / sizeof(TRACKS[0]); i++) {
        setUp();
        aka_look_set(look);
        play(&TRACKS[i], 60);
        fake_np.session.state = state == PAUSED ? AKA_SESSION_PAUSED : AKA_SESSION_PLAYING;
        aka_ui_lock_set(state == LOCKED);

        show_now();

        char name[NAME_BYTES];
        snprintf(name, sizeof(name), "np/%s_%d_%s.txt", LOOKS[look], TRACKS[i].number, suffix);
        assert_picture(name);
    }
}

static void test_cassette_as_the_mock_up(void)
{
    check_tracks(AKA_LOOK_CASSETTE, PLAYING, "playing");
    check_tracks(AKA_LOOK_CASSETTE, PAUSED, "paused");
    check_tracks(AKA_LOOK_CASSETTE, LOCKED, "locked");
}

static void test_loud_type_as_the_mock_up(void)
{
    check_tracks(AKA_LOOK_LOUD, PLAYING, "playing");
    check_tracks(AKA_LOOK_LOUD, PAUSED, "paused");
    check_tracks(AKA_LOOK_LOUD, LOCKED, "locked");
}

// The mock-up's stand-in cover, taken out of its picture of the card.
static void cover_of(const char *name, int left, int top, uint8_t bits[AKA_SESSION_COVER_BYTES])
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", AKA_GOLDEN_DIR, name);
    FILE *file = fopen(path, "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
    memset(bits, 0, AKA_SESSION_COVER_BYTES);
    char line[AKA_LCD_WIDTH + 2];
    for (int y = 0; y < top + AKA_TAGS_COVER_SIDE; y++) {
        TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), file));
        for (int x = 0; y >= top && x < AKA_TAGS_COVER_SIDE; x++) {
            if (line[left + x] == '#') {
                bits[(y - top) * 4 + x / 8] |= (uint8_t)(0x80 >> (x % 8));
            }
        }
    }
    fclose(file);
}

static void check_card(aka_look_t look, const char *name, int cover_at)
{
    setUp();
    aka_look_set(look);
    play(&TRACKS[0], 60);
    fake_np.session.has_cover = true;
    cover_of(name, cover_at, cover_at, fake_np.session.cover);
    show_now();

    long_push();

    assert_picture(name);
}

static void test_the_card_as_the_mock_up(void)
{
    check_card(AKA_LOOK_CASSETTE, "np/tape_card.txt", 4);
    check_card(AKA_LOOK_LOUD, "np/type_card.txt", 0);
}

static void test_the_volume_as_the_mock_up(void)
{
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        setUp();
        aka_look_set((aka_look_t)look);
        play(&TRACKS[0], 60);
        fake_np.volume = 40;
        show_now();

        key(AKA_KEY_ENC, AKA_KEY_ROTATE, 2);

        char name[NAME_BYTES];
        snprintf(name, sizeof(name), "np/%s_volume.txt", LOOKS[look]);
        assert_picture(name);
    }
}

static void test_the_reels_at_every_angle_and_place(void)
{
    static aka_np_view_t view;
    for (int percent = 0; percent <= 100; percent += 50) {
        for (int angle = 0; angle < 8; angle++) {
            play(&TRACKS[0], (uint32_t)percent);
            fake_np.session.duration_ms = 100000;
            aka_np_view_gather(&view);
            const aka_np_frame_t frame = {.reel_ms = (uint32_t)angle * 1000 + 50};

            aka_np_cassette_now(&view, &frame);
            TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_flush());

            char name[NAME_BYTES];
            snprintf(name, sizeof(name), "np/tape_reel_%d_%d.txt", percent, angle);
            fake_ui_assert_close(name, REEL_ALLOWED);
        }
    }
}

// ---------------- the knob ----------------

static void test_the_volume_stays_for_a_moment_after_the_last_step(void)
{
    play(&TRACKS[0], 60);
    aka_look_motion_set(AKA_MOTION_OFF);
    show_now();
    aka_lcd_fb_t now_playing;
    keep(&now_playing);

    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    aka_lcd_fb_t loud_31;
    keep(&loud_31);
    TEST_ASSERT_FALSE(same_as(&now_playing));

    fake_ui_advance(1000);
    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    fake_ui_advance(AKA_NP_VOLUME_MS - 1);
    TEST_ASSERT_FALSE(same_as(&now_playing));

    fake_ui_advance(2);
    TEST_ASSERT_TRUE(same_as(&now_playing));
}

static void test_holding_the_knob_opens_and_closes_the_card(void)
{
    aka_look_motion_set(AKA_MOTION_OFF);
    play(&TRACKS[0], 60);
    show_now();
    aka_lcd_fb_t now_playing;
    keep(&now_playing);

    long_push();
    aka_lcd_fb_t card;
    keep(&card);
    TEST_ASSERT_FALSE(same_as(&now_playing));
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("demo"));
    fake_ui_pump();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    fake_ui_pump();
    TEST_ASSERT_TRUE(same_as(&card));

    long_push();
    TEST_ASSERT_TRUE(same_as(&now_playing));
}

static void assert_command(int index, aka_session_cmd_t cmd, int32_t value)
{
    TEST_ASSERT_TRUE(fake_np.command_count > index);
    TEST_ASSERT_EQUAL(cmd, fake_np.commands[index]);
    TEST_ASSERT_EQUAL(value, fake_np.values[index]);
}

static void test_keys_go_to_the_session(void)
{
    play(&TRACKS[0], 60);
    show_now();

    key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    key(AKA_KEY_MX3, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX3, AKA_KEY_RELEASE, 0);
    key(AKA_KEY_MX3, AKA_KEY_REPEAT, 0);
    key(AKA_KEY_MX2, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX1, AKA_KEY_RELEASE, 0);
    key(AKA_KEY_ENC, AKA_KEY_ROTATE, 2);

    assert_command(0, AKA_SESSION_CMD_PLAY_PAUSE, 0);
    assert_command(1, AKA_SESSION_CMD_NEXT, 0);
    assert_command(2, AKA_SESSION_CMD_PREV, 0);
    assert_command(3, AKA_SESSION_CMD_PLAY_PAUSE, 0);
    assert_command(4, AKA_SESSION_CMD_VOLUME, 32);
    TEST_ASSERT_EQUAL(5, fake_np.command_count);
}

static void test_mx1_plays_or_pauses_on_its_release(void)
{
    play(&TRACKS[0], 60);
    show_now();

    key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL(0, fake_np.command_count);

    key(AKA_KEY_MX1, AKA_KEY_RELEASE, 0);
    assert_command(0, AKA_SESSION_CMD_PLAY_PAUSE, 0);
    TEST_ASSERT_EQUAL(1, fake_np.command_count);
}

static void test_a_held_mx1_does_not_play_or_pause(void)
{
    play(&TRACKS[0], 60);
    show_now();

    key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX1, AKA_KEY_LONG, 0);
    key(AKA_KEY_MX1, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL(0, fake_np.command_count);
}

// The key went down on another screen: its release is nothing here.
static void test_a_release_of_mx1_alone_does_nothing(void)
{
    play(&TRACKS[0], 60);
    show_now();

    key(AKA_KEY_MX1, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL(0, fake_np.command_count);
}

static void test_a_press_of_mx1_is_forgotten_with_the_screen(void)
{
    play(&TRACKS[0], 60);
    show_now();

    key(AKA_KEY_MX1, AKA_KEY_PRESS, 0);
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_push("demo"));
    fake_ui_pump();
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    fake_ui_pump();
    key(AKA_KEY_MX1, AKA_KEY_RELEASE, 0);

    TEST_ASSERT_EQUAL(0, fake_np.command_count);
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
}

static void test_mx4_opens_the_menu_and_back_returns(void)
{
    aka_look_set(AKA_LOOK_LOUD);
    play(&TRACKS[0], 60);
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_replace(AKA_NP_SCREEN));
    fake_ui_pump();
    TEST_ASSERT_TRUE(fake_np.visible);
    TEST_ASSERT_TRUE(fake_np.listening);

    key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING("menu", fake_ui.ui.stack[fake_ui.ui.depth - 1]->name);
    TEST_ASSERT_FALSE(fake_np.visible);
    TEST_ASSERT_FALSE(fake_np.listening);

    key(AKA_KEY_MX4, AKA_KEY_PRESS, 0);
    key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
    TEST_ASSERT_EQUAL_STRING(AKA_NP_SCREEN, fake_ui.ui.stack[fake_ui.ui.depth - 1]->name);
    TEST_ASSERT_TRUE(fake_np.visible);
    TEST_ASSERT_EQUAL(0, fake_np.command_count);
}

// ---------------- how often it is drawn ----------------

// Pictures drawn in 2 s, the session's position moving and the screen asked for
// once a second, as the port does.
static int pictures_in_two_seconds(void)
{
    const int before = fake_np.pictures;
    for (int second = 0; second < 2; second++) {
        fake_ui_advance(999);
        if (fake_np.session.state == AKA_SESSION_PLAYING) {
            fake_np.session.position_ms += 1000;
            redraw();
        }
        fake_ui_advance(1);
    }
    return fake_np.pictures - before;
}

static void test_pictures_while_things_may_move_and_while_not(void)
{
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        setUp();
        aka_look_set((aka_look_t)look);
        play(&TRACKS[0], 60);
        show_now();
        TEST_ASSERT_INT_WITHIN(5, 31, pictures_in_two_seconds());
        TEST_ASSERT_EQUAL(look == AKA_LOOK_LOUD, fake_np.listening);

        aka_look_motion_set(AKA_MOTION_OFF);
        redraw();
        TEST_ASSERT_TRUE(pictures_in_two_seconds() <= 3);
        TEST_ASSERT_FALSE(fake_np.listening);

        aka_look_motion_set(AKA_MOTION_ON);
        fake_np.session.state = AKA_SESSION_PAUSED;
        redraw();
        TEST_ASSERT_TRUE(pictures_in_two_seconds() <= 6);
        TEST_ASSERT_FALSE(fake_np.listening);
    }
}

static void test_long_texts_do_not_hurry_a_screen_that_may_not_move(void)
{
    static const track_t LONG = {0,
                                 "Shine On You Crazy Diamond, parts one to five",
                                 "A very long name of a band that does not fit",
                                 "Wish",
                                 "FLAC 24/192",
                                 811};
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        setUp();
        aka_look_set((aka_look_t)look);
        aka_look_motion_set(AKA_MOTION_OFF);
        play(&LONG, 60);
        show_now();

        TEST_ASSERT_TRUE(pictures_in_two_seconds() <= 3);
    }
}

// Snapcast and USB audio report no position: nothing else asks for a picture.
static void test_a_fixed_position_does_not_freeze_a_screen_that_may_not_move(void)
{
    static const track_t LONG = {
        0, "Shine On You Crazy Diamond, parts one to five", "A band", "Wish", "FLAC 24/192", 811};
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        setUp();
        aka_look_set((aka_look_t)look);
        aka_look_motion_set(AKA_MOTION_OFF);
        play(&LONG, 0);
        show_now();
        aka_lcd_fb_t first;
        keep(&first);
        const int before = fake_np.pictures;

        fake_ui_advance(7500);

        TEST_ASSERT_FALSE(same_as(&first)); // scrolled, and Loud type's format
        TEST_ASSERT_TRUE(fake_np.pictures - before <= 7);
        TEST_ASSERT_FALSE(fake_np.listening);
    }
}

static void test_the_dark_backlight_stops_the_movement(void)
{
    play(&TRACKS[0], 60);
    aka_ui_backlight_set(false);
    show_now();

    TEST_ASSERT_TRUE(pictures_in_two_seconds() <= 3);
}

static void test_the_reels_turn_only_while_playing(void)
{
    play(&TRACKS[0], 60);
    show_now();
    aka_lcd_fb_t first;
    keep(&first);

    fake_ui_advance(500);
    TEST_ASSERT_FALSE(same_as(&first));

    fake_np.session.state = AKA_SESSION_PAUSED;
    redraw();
    aka_lcd_fb_t paused;
    keep(&paused);
    fake_ui_advance(500);
    TEST_ASSERT_TRUE(same_as(&paused));
}

static void test_the_times_of_a_paused_track_blink(void)
{
    play(&TRACKS[0], 60);
    fake_np.session.state = AKA_SESSION_PAUSED;
    show_now();
    const int shown = fake_ui_pixels(0, 40, 24, 47);

    fake_ui_advance(900);
    TEST_ASSERT_TRUE(fake_ui_pixels(0, 40, 24, 47) > shown); // no dark gaps of digits
    fake_ui_advance(400);
    TEST_ASSERT_EQUAL(shown, fake_ui_pixels(0, 40, 24, 47));
}

static void test_the_letters_follow_the_bands(void)
{
    aka_look_set(AKA_LOOK_LOUD);
    play(&TRACKS[0], 60);
    show_now();
    aka_lcd_fb_t full;
    keep(&full);

    memset(fake_np.levels, 0, sizeof(fake_np.levels));
    fake_ui_advance(2 * AKA_NP_FRAME_MS);

    TEST_ASSERT_FALSE(same_as(&full));
}

// ---------------- what is missing ----------------

static void test_radio_is_live_without_progress(void)
{
    aka_look_set(AKA_LOOK_LOUD);
    fake_np_playing("Radio", "MP3 16/44.1", 65000, 0);

    show_now();

    aka_lcd_fb_t shown;
    aka_lcd_snapshot(&shown);
    TEST_ASSERT_FALSE(aka_fb_get(&shown, 0, 0)); // nothing turned dark
    aka_lcd_fb_t live;
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    aka_type_mini("LIVE", 83 - aka_type_mini_width("LIVE"), 42, AKA_INK_DARK);
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_flush());
    aka_lcd_snapshot(&live);
    for (int y = 42; y < 47; y++) {
        for (int x = 83 - 15; x < 83; x++) {
            TEST_ASSERT_EQUAL(aka_fb_get(&live, x, y), aka_fb_get(&shown, x, y));
        }
    }
}

static void test_without_tags_the_session_title_is_the_file_name(void)
{
    // The player reports the file's name as its title; no cover: the card has the
    // Library icon.
    fake_np_playing("tag_none", "FLAC 16/44.1", 0, 3000);
    aka_np_media_playing(SONG, 0);
    aka_np_media_serve();
    static aka_np_view_t view;
    aka_np_view_gather(&view);
    TEST_ASSERT_EQUAL_STRING("tag_none", view.title);
    TEST_ASSERT_NULL(view.cover);
    show_now();
    long_push();

    aka_lcd_fb_t card;
    keep(&card);
    aka_look_icon(9, 9, AKA_LOOK_ICON_LIBRARY, AKA_INK_DARK);
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_flush());
    TEST_ASSERT_TRUE(same_as(&card)); // it was there already
}

static void test_tags_and_cover_of_the_file_that_plays(void)
{
    fake_np_playing("tag_vorbis", "FLAC 16/44.1", 1000, 120000);
    snprintf(fake_np.tags.title, sizeof(fake_np.tags.title), "Test Title");
    fake_np.cover.source = AKA_TAGS_COVER_EMBEDDED;
    memset(fake_np.cover.bits, 0xFF, sizeof(fake_np.cover.bits));
    aka_np_media_playing(SONG, 0);
    aka_np_media_serve();
    show_now();

    long_push();

    TEST_ASSERT_EQUAL(32 * 32, fake_ui_pixels(4, 4, 36, 36));
}

static void test_nothing_to_play(void)
{
    fake_np.queue_length = 12;
    for (int look = 0; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        show_now();
        redraw();
        aka_lcd_fb_t shown;
        keep(&shown);
        long_push(); // there is no card of nothing
        TEST_ASSERT_TRUE(same_as(&shown));

        aka_look_notice(AKA_LOOK_ICON_LIBRARY, "No track", "Queue: 12");
        TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_flush());
        TEST_ASSERT_TRUE(same_as(&shown));
    }
}

static void test_times_from_an_hour_on(void)
{
    aka_look_motion_set(AKA_MOTION_OFF);
    fake_np_playing("Long", "FLAC 16/44.1", 3723000, 7446000);
    show_now();
    aka_lcd_fb_t shown;
    keep(&shown);

    // "1:02:03" at the left, "-1:02:03" at the right of the cassette's foot.
    aka_type_rect(0, 40, 26, 7, AKA_INK_DARK);
    aka_type_mini("1:02:03", 4, 41, AKA_INK_CLEAR);
    TEST_ASSERT_EQUAL(ESP_OK, aka_lcd_flush());
    aka_lcd_fb_t drawn;
    aka_lcd_snapshot(&drawn);
    for (int y = 41; y < 46; y++) {
        for (int x = 4; x < 4 + aka_type_mini_width("1:02:03"); x++) {
            TEST_ASSERT_EQUAL(aka_fb_get(&drawn, x, y), aka_fb_get(&shown, x, y));
        }
    }
}

static void test_the_second_mark_is_bluetooth_or_the_lock(void)
{
    aka_look_motion_set(AKA_MOTION_OFF);
    play(&TRACKS[0], 60);
    show_now();
    const int with_bluetooth = fake_ui_pixels(75, 31, 80, 38);

    fake_np.bluetooth = false;
    redraw();
    const int without = fake_ui_pixels(75, 31, 80, 38);
    aka_ui_lock_set(true);
    fake_ui_pump();
    redraw();
    const int locked = fake_ui_pixels(75, 31, 80, 38);

    // Light marks on the dark shell: the more of the mark, the fewer pixels on.
    TEST_ASSERT_EQUAL(5 * 7, without);
    TEST_ASSERT_TRUE(with_bluetooth < without);
    TEST_ASSERT_TRUE(locked < with_bluetooth);
}

static uint32_t signature(void)
{
    static aka_np_view_t view;
    aka_np_view_gather(&view);
    return aka_np_view_signature(&view);
}

static void test_the_signature_changes_with_what_is_shown(void)
{
    play(&TRACKS[0], 92);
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
    fake_np.bluetooth = false;
    const uint32_t without = signature();
    TEST_ASSERT_TRUE(without != queued);
    fake_np.power.soc_percent--;
    TEST_ASSERT_TRUE(signature() != without);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_cassette_as_the_mock_up);
    RUN_TEST(test_loud_type_as_the_mock_up);
    RUN_TEST(test_the_card_as_the_mock_up);
    RUN_TEST(test_the_volume_as_the_mock_up);
    RUN_TEST(test_the_reels_at_every_angle_and_place);
    RUN_TEST(test_the_volume_stays_for_a_moment_after_the_last_step);
    RUN_TEST(test_holding_the_knob_opens_and_closes_the_card);
    RUN_TEST(test_keys_go_to_the_session);
    RUN_TEST(test_mx1_plays_or_pauses_on_its_release);
    RUN_TEST(test_a_held_mx1_does_not_play_or_pause);
    RUN_TEST(test_a_release_of_mx1_alone_does_nothing);
    RUN_TEST(test_a_press_of_mx1_is_forgotten_with_the_screen);
    RUN_TEST(test_the_knob_cannot_jump_loud);
    RUN_TEST(test_a_failed_command_changes_nothing);
    RUN_TEST(test_mx4_opens_the_menu_and_back_returns);
    RUN_TEST(test_pictures_while_things_may_move_and_while_not);
    RUN_TEST(test_long_texts_do_not_hurry_a_screen_that_may_not_move);
    RUN_TEST(test_a_fixed_position_does_not_freeze_a_screen_that_may_not_move);
    RUN_TEST(test_the_dark_backlight_stops_the_movement);
    RUN_TEST(test_the_reels_turn_only_while_playing);
    RUN_TEST(test_the_times_of_a_paused_track_blink);
    RUN_TEST(test_the_letters_follow_the_bands);
    RUN_TEST(test_radio_is_live_without_progress);
    RUN_TEST(test_without_tags_the_session_title_is_the_file_name);
    RUN_TEST(test_tags_and_cover_of_the_file_that_plays);
    RUN_TEST(test_nothing_to_play);
    RUN_TEST(test_times_from_an_hour_on);
    RUN_TEST(test_the_second_mark_is_bluetooth_or_the_lock);
    RUN_TEST(test_the_signature_changes_with_what_is_shown);
    return UNITY_END();
}
