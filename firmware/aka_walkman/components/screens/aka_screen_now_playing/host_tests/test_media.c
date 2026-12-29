// Tags and cover of the local file that plays, and how they join the session.
#include <string.h>

#include "fake_np.h"
#include "fake_ui.h"
#include "unity.h"

#define SONG "/sdcard/a.flac"
#define OTHER "/sdcard/b.flac"

static aka_np_view_t view;

void setUp(void)
{
    fake_np_reset();
    fake_ui_start(); // publishing asks the UI to draw
    fake_np_playing("a", "FLAC 16/44.1", 0, 1000);
    snprintf(fake_np.tags.title, sizeof(fake_np.tags.title), "Title");
    snprintf(fake_np.tags.artist, sizeof(fake_np.tags.artist), "Artist");
    snprintf(fake_np.tags.album, sizeof(fake_np.tags.album), "Album");
    fake_np.cover.source = AKA_TAGS_COVER_FOLDER;
    memset(fake_np.cover.bits, 0xA5, sizeof(fake_np.cover.bits));
}

void tearDown(void) {}

static void play(const char *path, uint16_t cue_track)
{
    aka_np_media_playing(path, cue_track);
    aka_np_media_serve();
    aka_np_view_gather(&view);
}

static void test_the_tags_and_cover_of_a_file_are_shown(void)
{
    play(SONG, 0);

    TEST_ASSERT_EQUAL_STRING("Title", view.title);
    TEST_ASSERT_EQUAL_STRING("Artist", view.artist);
    TEST_ASSERT_EQUAL_STRING("Album", view.album);
    TEST_ASSERT_NOT_NULL(view.cover);
    TEST_ASSERT_EQUAL_MEMORY(fake_np.cover.bits, view.cover, AKA_TAGS_COVER_BYTES);
}

static void test_before_the_card_is_read_the_session_is_shown(void)
{
    aka_np_media_playing(SONG, 0);
    aka_np_view_gather(&view);

    TEST_ASSERT_EQUAL_STRING("a", view.title);
    TEST_ASSERT_EQUAL_STRING("", view.artist);
    TEST_ASSERT_NULL(view.cover);
    TEST_ASSERT_EQUAL(0, fake_np.tags_reads);
    TEST_ASSERT_EQUAL(1, fake_np.wakes);
}

static void test_a_file_without_tags_keeps_its_name(void)
{
    fake_np.tags = (aka_tags_t){0};
    fake_np.cover.source = AKA_TAGS_COVER_NONE;

    play(SONG, 0);

    TEST_ASSERT_EQUAL_STRING("a", view.title);
    TEST_ASSERT_NULL(view.cover);
}

static void test_a_file_that_cannot_be_read(void)
{
    fake_np.tags_result = ESP_FAIL;

    play(SONG, 0);

    TEST_ASSERT_EQUAL_STRING("a", view.title);
    TEST_ASSERT_EQUAL(0, fake_np.cover_reads);
}

static void test_another_source_is_shown_as_it_is(void)
{
    play(SONG, 0);
    snprintf(fake_np.session.source, sizeof(fake_np.session.source), "airplay");
    snprintf(fake_np.session.title, sizeof(fake_np.session.title), "From the phone");

    aka_np_view_gather(&view);

    TEST_ASSERT_EQUAL_STRING("From the phone", view.title);
    TEST_ASSERT_EQUAL_STRING("", view.artist);
    TEST_ASSERT_NULL(view.cover);
}

static void test_a_byte_source_of_the_local_player_is_no_file(void)
{
    play(SONG, 0);

    play(NULL, 0);

    TEST_ASSERT_EQUAL_STRING("a", view.title);
    TEST_ASSERT_NULL(view.cover);
    TEST_ASSERT_EQUAL(1, fake_np.tags_reads);
}

static void test_a_cue_track_keeps_its_own_title(void)
{
    fake_np_playing("album #3", "FLAC 16/44.1", 0, 1000);

    play(SONG, 3);

    TEST_ASSERT_EQUAL_STRING("album #3", view.title);
    TEST_ASSERT_EQUAL_STRING("Artist", view.artist);
}

static void test_the_tags_of_the_last_file_are_not_shown_for_the_next(void)
{
    play(SONG, 0);

    aka_np_media_playing(OTHER, 0);
    aka_np_view_gather(&view);

    TEST_ASSERT_EQUAL_STRING("a", view.title);
    TEST_ASSERT_NULL(view.cover);
}

static void look_while_reading(void)
{
    aka_np_view_gather(&view);
    TEST_ASSERT_EQUAL_STRING("Title", view.title);
    TEST_ASSERT_NOT_NULL(view.cover);
}

static void test_the_same_file_again_does_not_blink(void)
{
    play(SONG, 0);
    fake_np.during_tags = look_while_reading;

    play(SONG, 0);

    TEST_ASSERT_EQUAL(2, fake_np.tags_reads);
    TEST_ASSERT_NOT_NULL(view.cover);
}

static void skip_to_the_next(void)
{
    aka_np_media_playing(OTHER, 0);
}

static void test_a_cover_is_not_read_for_a_file_that_was_skipped(void)
{
    fake_np.during_tags = skip_to_the_next;

    play(SONG, 0);
    TEST_ASSERT_EQUAL(0, fake_np.cover_reads);

    aka_np_media_serve();
    aka_np_view_gather(&view);
    TEST_ASSERT_EQUAL(1, fake_np.cover_reads);
    TEST_ASSERT_EQUAL_STRING("Title", view.title);
}

static void test_nothing_new_reads_nothing(void)
{
    aka_np_media_serve();
    play(SONG, 0);
    aka_np_media_serve();

    TEST_ASSERT_EQUAL(1, fake_np.tags_reads);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_tags_and_cover_of_a_file_are_shown);
    RUN_TEST(test_before_the_card_is_read_the_session_is_shown);
    RUN_TEST(test_a_file_without_tags_keeps_its_name);
    RUN_TEST(test_a_file_that_cannot_be_read);
    RUN_TEST(test_another_source_is_shown_as_it_is);
    RUN_TEST(test_a_byte_source_of_the_local_player_is_no_file);
    RUN_TEST(test_a_cue_track_keeps_its_own_title);
    RUN_TEST(test_the_tags_of_the_last_file_are_not_shown_for_the_next);
    RUN_TEST(test_the_same_file_again_does_not_blink);
    RUN_TEST(test_a_cover_is_not_read_for_a_file_that_was_skipped);
    RUN_TEST(test_nothing_new_reads_nothing);
    return UNITY_END();
}
