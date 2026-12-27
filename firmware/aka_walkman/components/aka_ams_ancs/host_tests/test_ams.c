// E-1: Entity Update packets as an iPhone sends them (entity, attribute, flags,
// UTF-8 value), from Apple's AMS specification.
#include <string.h>

#include "aka_ams.h"
#include "unity.h"

#define NOW 10000u

static aka_ams_state_t state;

void setUp(void)
{
    state = (aka_ams_state_t){0};
}

void tearDown(void) {}

static bool update(uint8_t entity, uint8_t attribute, const char *value, uint32_t now)
{
    uint8_t packet[256] = {entity, attribute, 0};
    const size_t length = strlen(value);
    memcpy(packet + 3, value, length);
    return aka_ams_apply(&state, packet, length + 3, now);
}

static void test_track_title_artist_album_and_duration(void)
{
    static const uint8_t title[] = {2, 2, 0, 'S', 'o', ' ', 'W', 'h', 'a', 't'};
    TEST_ASSERT_TRUE(aka_ams_apply(&state, title, sizeof(title), NOW));
    TEST_ASSERT_TRUE(update(2, 0, "Miles Davis", NOW));
    TEST_ASSERT_TRUE(update(2, 1, "Kind of Blue", NOW));
    TEST_ASSERT_TRUE(update(2, 3, "545.306", NOW));
    TEST_ASSERT_EQUAL_STRING("So What", state.title);
    TEST_ASSERT_EQUAL_STRING("Miles Davis", state.artist);
    TEST_ASSERT_EQUAL_STRING("Kind of Blue", state.album);
    TEST_ASSERT_EQUAL_UINT32(545306, state.duration_ms);
}

static void test_player_state_and_position(void)
{
    TEST_ASSERT_TRUE(update(0, 1, "1,1.0,12.345", NOW));
    TEST_ASSERT_EQUAL_INT(AKA_AMS_PLAYING, state.playback);
    TEST_ASSERT_EQUAL_INT32(1000, state.rate_permille);
    TEST_ASSERT_EQUAL_UINT32(12345, state.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(14345, aka_ams_position(&state, NOW + 2000));
    TEST_ASSERT_TRUE(update(0, 1, "0,0.0,20", NOW));
    TEST_ASSERT_EQUAL_INT(AKA_AMS_PAUSED, state.playback);
    TEST_ASSERT_EQUAL_UINT32(20000, aka_ams_position(&state, NOW + 2000));
}

static void test_position_stays_within_the_track(void)
{
    update(2, 3, "10", NOW);
    update(0, 1, "1,1.0,9", NOW);
    TEST_ASSERT_EQUAL_UINT32(10000, aka_ams_position(&state, NOW + 60000));
    update(0, 1, "2,-2.0,1", NOW); // rewinding
    TEST_ASSERT_EQUAL_UINT32(0, aka_ams_position(&state, NOW + 60000));
}

static void test_volume(void)
{
    TEST_ASSERT_TRUE(update(0, 2, "0.5625", NOW));
    TEST_ASSERT_EQUAL_INT(56, state.volume_percent);
    update(0, 2, "7", NOW);
    TEST_ASSERT_EQUAL_INT(100, state.volume_percent);
}

static void test_nonsense_changes_nothing(void)
{
    static const uint8_t shorter[] = {2, 2};
    TEST_ASSERT_FALSE(aka_ams_apply(&state, shorter, sizeof(shorter), NOW));
    TEST_ASSERT_FALSE(update(1, 0, "3", NOW)); // the queue is not shown
    TEST_ASSERT_FALSE(update(9, 0, "x", NOW));
    TEST_ASSERT_FALSE(update(2, 9, "x", NOW));
    update(0, 1, "nan,1e99,-5", NOW);
    TEST_ASSERT_EQUAL_INT(AKA_AMS_PAUSED, state.playback);
    TEST_ASSERT_EQUAL_INT32(0, state.rate_permille);
    TEST_ASSERT_EQUAL_UINT32(0, state.elapsed_ms);
}

static void test_long_title_is_cut_at_a_character(void)
{
    char value[200];
    memset(value, 'a', 126);
    strcpy(value + 126, "\xc3\xa9tail"); // the two bytes straddle the limit
    update(2, 2, value, NOW);
    TEST_ASSERT_EQUAL_size_t(126, strlen(state.title));
}

static void test_session_shows_the_track(void)
{
    static aka_session_info_t info;
    update(2, 2, "So What", NOW);
    update(2, 0, "Miles Davis", NOW);
    update(2, 3, "545", NOW);
    update(0, 1, "1,1.0,3", NOW);
    aka_ams_session_info(&state, NOW + 1000, &info);
    TEST_ASSERT_EQUAL_STRING("PHONE", info.source);
    TEST_ASSERT_EQUAL_STRING("So What", info.title);
    TEST_ASSERT_EQUAL_STRING("Miles Davis", info.artist);
    TEST_ASSERT_EQUAL_UINT32(545000, info.duration_ms);
    TEST_ASSERT_EQUAL_UINT32(4000, info.position_ms);
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PLAYING, info.state);
}

// E-7's text: nothing to play, and no iPhone at all.
static void test_nothing_playing_shows_phone_idle(void)
{
    static aka_session_info_t info;
    update(2, 0, "left over", NOW);
    aka_ams_session_info(&state, NOW, &info);
    TEST_ASSERT_EQUAL_STRING("Phone idle", info.title);
    TEST_ASSERT_EQUAL_STRING("", info.artist);
    TEST_ASSERT_EQUAL_INT(AKA_SESSION_PAUSED, info.state);
    aka_ams_session_info(NULL, NOW, &info);
    TEST_ASSERT_EQUAL_STRING("Phone idle", info.title);
}

static void test_offered_commands(void)
{
    static const uint8_t offered[] = {0, 1, 2, 3, 4, 11, 200};
    const uint32_t mask = aka_ams_commands(offered, sizeof(offered));
    TEST_ASSERT_EQUAL_HEX32(0x81F, mask);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_track_title_artist_album_and_duration);
    RUN_TEST(test_player_state_and_position);
    RUN_TEST(test_position_stays_within_the_track);
    RUN_TEST(test_volume);
    RUN_TEST(test_nonsense_changes_nothing);
    RUN_TEST(test_long_title_is_cut_at_a_character);
    RUN_TEST(test_session_shows_the_track);
    RUN_TEST(test_nothing_playing_shows_phone_idle);
    RUN_TEST(test_offered_commands);
    return UNITY_END();
}
