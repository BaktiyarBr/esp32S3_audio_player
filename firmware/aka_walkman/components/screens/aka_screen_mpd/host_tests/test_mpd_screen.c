// The MPD screen: artists, their albums, their tracks, pages, play and add
// (ticket 044, FR-3).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aka_mpd.h"
#include "aka_screen_mpd_priv.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

#define ODD_ARTIST "Guns N' \"Roses\""

static struct {
    aka_mpd_query_t query; // the last one asked for
    uint32_t ticket;
    uint32_t answered;
    esp_err_t result;
    unsigned entries; // of the answer
    bool more;
    const char *first; // name of the first entry
    int plays;
    unsigned played;
    aka_mpd_query_t played_query;
    char added[AKA_MPD_URI_BYTES];
    int allocations;
} fake;

esp_err_t aka_mpd_browse(const aka_mpd_query_t *query, uint32_t *ticket)
{
    fake.query = *query;
    *ticket = ++fake.ticket;
    return ESP_OK;
}

esp_err_t aka_mpd_page(uint32_t ticket, aka_mpd_page_t *page)
{
    if (ticket != fake.answered) {
        return ESP_ERR_TIMEOUT;
    }
    if (fake.result != ESP_OK) {
        return fake.result;
    }
    memset(page, 0, sizeof(*page));
    page->offset = fake.query.offset;
    page->count = fake.entries;
    page->more = fake.more;
    for (unsigned i = 0; i < fake.entries; i++) {
        snprintf(page->entries[i].name, sizeof(page->entries[i].name), "Name %u",
                 fake.query.offset + i);
        if (fake.query.kind == AKA_MPD_TRACKS) {
            snprintf(page->entries[i].uri, sizeof(page->entries[i].uri), "dir/%u.flac", i);
        }
    }
    if (fake.first != NULL && fake.entries > 0) {
        snprintf(page->entries[0].name, sizeof(page->entries[0].name), "%s", fake.first);
    }
    return ESP_OK;
}

esp_err_t aka_mpd_play_album(const aka_mpd_query_t *query, unsigned index)
{
    fake.plays++;
    fake.played = index;
    fake.played_query = *query;
    return ESP_OK;
}

esp_err_t aka_mpd_add(const char *uri)
{
    snprintf(fake.added, sizeof(fake.added), "%s", uri);
    return ESP_OK;
}

void *aka_screen_mpd_port_alloc(size_t bytes)
{
    fake.allocations++;
    return malloc(bytes);
}

void aka_screen_mpd_port_free(void *memory)
{
    fake.allocations -= memory != NULL ? 1 : 0;
    free(memory);
}

static void now_draw(void) {}
static const aka_screen_ops_t NOW_OPS = {.draw = now_draw};
AKA_SCREEN(now, NOW_OPS);

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

// The answer to the last request comes.
static void answer(unsigned entries, bool more)
{
    fake.entries = entries;
    fake.more = more;
    fake.answered = fake.ticket;
    fake.result = ESP_OK;
    aka_ui_redraw();
    fake_ui_pump();
}

static void press(void)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
}
static void turn(int steps)
{
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, steps);
}
static void back(void)
{
    fake_ui_key(AKA_KEY_MX4, AKA_KEY_RELEASE, 0);
}

static void show(void)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show("mpd"));
    fake_ui_pump();
}

void setUp(void)
{
    const uint32_t ticket = fake.ticket;
    const int allocations = fake.allocations;
    memset(&fake, 0, sizeof(fake));
    fake.ticket = ticket;
    fake.allocations = allocations;
    fake_ui_start();
    show();
}

// Back to the artists, so that the next test starts there.
void tearDown(void)
{
    for (int i = 0; i < 3 && strcmp(top(), "mpd") == 0; i++) {
        back();
    }
    // Only the screen's place stays.
    TEST_ASSERT_LESS_OR_EQUAL(1, fake.allocations);
}

static void test_down_to_a_track_and_play_it(void)
{
    TEST_ASSERT_EQUAL(AKA_MPD_ARTISTS, fake.query.kind);
    fake.first = ODD_ARTIST;
    answer(3, false);
    press();
    TEST_ASSERT_EQUAL(AKA_MPD_ALBUMS, fake.query.kind);
    TEST_ASSERT_EQUAL_STRING(ODD_ARTIST, fake.query.artist);
    fake.first = "Appetite";
    answer(2, false);
    press();
    TEST_ASSERT_EQUAL(AKA_MPD_TRACKS, fake.query.kind);
    TEST_ASSERT_EQUAL_STRING("Appetite", fake.query.album);
    fake.first = NULL;
    answer(5, false);
    turn(2);
    press();
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_EQUAL(2, fake.played);
    TEST_ASSERT_EQUAL_STRING(ODD_ARTIST, fake.played_query.artist);
    TEST_ASSERT_EQUAL_STRING("now", top());
    // Back from "now": the same track is selected.
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    fake_ui_pump();
    answer(5, false);
    press();
    TEST_ASSERT_EQUAL(2, fake.played);
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_pop());
    fake_ui_pump();
    answer(5, false);
}

static void test_hold_adds_a_track(void)
{
    answer(1, false);
    press();
    answer(1, false);
    press();
    answer(3, false);
    turn(1);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
    TEST_ASSERT_EQUAL_STRING("dir/1.flac", fake.added);
    TEST_ASSERT_EQUAL(0, fake.plays);
}

static void test_pages_of_fifty(void)
{
    answer(AKA_MPD_PAGE, true);
    turn(AKA_MPD_PAGE); // the row "more"
    press();
    TEST_ASSERT_EQUAL(AKA_MPD_PAGE, fake.query.offset);
    answer(7, false);
    turn(-1); // the row "previous"
    press();
    TEST_ASSERT_EQUAL(0, fake.query.offset);
    answer(AKA_MPD_PAGE, true);
}

// ticket 056, E-3
static void test_what_the_screen_shows(void)
{
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("MPD artists", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("Loading...", look_spy.text);
    answer(0, false);
    TEST_ASSERT_EQUAL_STRING("Nothing here", look_spy.text);
    back();
    show();
    fake.first = "";
    answer(2, true);
    TEST_ASSERT_EQUAL(LOOK_SPY_ROWS, look_spy.kind);
    TEST_ASSERT_EQUAL_INT(3, look_spy.count);
    TEST_ASSERT_EQUAL_STRING("(unknown)", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("Name 1", look_spy_row(1));
    TEST_ASSERT_EQUAL_STRING("More...", look_spy_row(2));
    turn(2);
    press();
    fake.first = NULL;
    answer(1, false);
    TEST_ASSERT_TRUE(look_spy.values); // so that Cassette shows it above the chosen row
    TEST_ASSERT_EQUAL_STRING("Previous=Page 2", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("Name 50", look_spy_row(1));
    TEST_ASSERT_EQUAL_INT(1, look_spy.selected);
    turn(-1);
    press();
    answer(AKA_MPD_PAGE, true);
}

static void test_back_goes_up_one_level_then_leaves(void)
{
    answer(3, false);
    turn(1);
    press();
    TEST_ASSERT_EQUAL(AKA_MPD_ALBUMS, fake.query.kind);
    back();
    TEST_ASSERT_EQUAL(AKA_MPD_ARTISTS, fake.query.kind);
    TEST_ASSERT_EQUAL_STRING("mpd", top());
    answer(3, false);
    press(); // the artist that was chosen is still selected
    TEST_ASSERT_EQUAL_STRING("Name 1", fake.query.artist);
    back();
    back();
    TEST_ASSERT_NOT_EQUAL(0, strcmp(top(), "mpd"));
}

static void test_no_answer_and_retry(void)
{
    const uint32_t first = fake.ticket;
    press(); // still loading: nothing
    TEST_ASSERT_EQUAL(first, fake.ticket);
    fake.answered = fake.ticket;
    fake.result = ESP_FAIL;
    aka_ui_redraw();
    fake_ui_pump();
    TEST_ASSERT_EQUAL_STRING("No answer - push: retry", look_spy.text);
    fake.answered = 0;
    press();
    TEST_ASSERT_EQUAL(first + 1, fake.ticket);
    answer(1, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_down_to_a_track_and_play_it);
    RUN_TEST(test_hold_adds_a_track);
    RUN_TEST(test_pages_of_fifty);
    RUN_TEST(test_what_the_screen_shows);
    RUN_TEST(test_back_goes_up_one_level_then_leaves);
    RUN_TEST(test_no_answer_and_retry);
    return UNITY_END();
}
