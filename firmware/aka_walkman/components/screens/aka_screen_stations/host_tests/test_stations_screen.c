// The radio's station screen: the list from the card, favourites first, play
// with a push (ticket 041, FR-2).
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "aka_radio.h"
#include "aka_screen_stations_priv.h"
#include "fake_ui.h"
#include "look_spy.h"
#include "unity.h"

#define LIST "./card/stations.m3u"

static struct {
    int plays;
    size_t played;
    int current;
    int allocations;
} fake;

esp_err_t aka_radio_play(size_t index)
{
    fake.plays++;
    fake.played = index;
    return ESP_OK;
}

int aka_radio_current(void)
{
    return fake.current;
}

void *aka_screen_stations_port_alloc(size_t bytes)
{
    fake.allocations++;
    return malloc(bytes);
}

void aka_screen_stations_port_free(void *memory)
{
    fake.allocations -= memory != NULL ? 1 : 0;
    free(memory);
}

const char *aka_screen_stations_port_path(void)
{
    return LIST;
}

static const char *top(void)
{
    return fake_ui.ui.stack[fake_ui.ui.depth - 1]->name;
}

static void show(const char *name)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_ui_show(name));
    fake_ui_pump();
}

static void add(const char *name, const char *url)
{
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_add(LIST, name, url));
}

void setUp(void)
{
    mkdir("./card", 0775);
    unlink(LIST);
    fake.plays = 0;
    fake.current = -1;
    fake_ui_start();
    aka_look_set(AKA_LOOK_CASSETTE);
}

void tearDown(void) {}

static void test_one_station(void)
{
    add("test", "http://h:8000/stream");
    show("stations");
    TEST_ASSERT_EQUAL_STRING("test=LIVE", look_spy_row(0));
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL(1, fake.plays);
    TEST_ASSERT_EQUAL(0, fake.played);
}

static void test_favourites_come_first(void)
{
    add("One", "http://one/");
    add("Two", "http://two/");
    add("Three", "http://three/");
    TEST_ASSERT_EQUAL(ESP_OK, aka_stations_set_favourite(LIST, 2, true));
    show("stations");
    TEST_ASSERT_EQUAL_STRING("+Three=LIVE", look_spy_row(0));
    TEST_ASSERT_EQUAL_STRING("One=LIVE", look_spy_row(1));
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0); // the selected one is station 0
    TEST_ASSERT_EQUAL(0, fake.played);
    show("stations");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, -1); // above it: the favourite
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL(2, fake.played);
}

static void test_hold_toggles_the_favourite(void)
{
    add("One", "http://one/");
    add("Two", "http://two/");
    show("stations");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_LONG, 0);
    aka_station_t stations[4];
    TEST_ASSERT_EQUAL(2, aka_stations_load(LIST, stations, 4));
    TEST_ASSERT_TRUE(stations[1].favourite);
    // The same station stays selected.
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL(1, fake.played);
}

static void test_empty_list(void)
{
    show("stations");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_PUSH, 0);
    TEST_ASSERT_EQUAL(0, fake.plays);
    TEST_ASSERT_EQUAL_STRING("stations", top());
    TEST_ASSERT_EQUAL(LOOK_SPY_NOTICE, look_spy.kind);
    TEST_ASSERT_EQUAL_STRING("Radio", look_spy.title);
    TEST_ASSERT_EQUAL_STRING("No stations, use: radio add", look_spy.text);
}

// ticket 056, E-2
static void test_the_list_looks_like_the_mock_up(void)
{
    static const char *const NAMES[] = {"FIP", "KEXP", "NTS 1", "SomaFM Drone Zone",
                                        "Radio Paradise"};
    static const char *const LOOKS[] = {"tape", "type"};
    for (int i = 0; i < 5; i++) {
        add(NAMES[i], "http://h:8000/stream");
    }
    show("stations");
    fake_ui_key(AKA_KEY_ENC, AKA_KEY_ROTATE, 1);
    for (int look = AKA_LOOK_CASSETTE; look <= AKA_LOOK_LOUD; look++) {
        aka_look_set((aka_look_t)look);
        fake_ui_pump();
        fake_ui_advance(800); // past a slide
        char path[64];
        snprintf(path, sizeof(path), "screens/%s_stations.txt", LOOKS[look]);
        fake_ui_assert_close(path, 40);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_one_station);
    RUN_TEST(test_favourites_come_first);
    RUN_TEST(test_hold_toggles_the_favourite);
    RUN_TEST(test_empty_list);
    RUN_TEST(test_the_list_looks_like_the_mock_up);
    return UNITY_END();
}
