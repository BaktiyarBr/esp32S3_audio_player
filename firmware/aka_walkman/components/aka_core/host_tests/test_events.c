// All shared event ids exist, are distinct and have their payload structs.
#include <string.h>

#include "aka_events.h"
#include "unity.h"

static const aka_event_id_t all_ids[] = {
    AKA_EVENT_SD_MOUNTED,      AKA_EVENT_SD_REMOVED,      AKA_EVENT_SD_ERROR,
    AKA_EVENT_PWR_KEY_DOWN,    AKA_EVENT_PWR_KEY_UP,      AKA_EVENT_BATT_LOW,
    AKA_EVENT_BATT_CRITICAL,   AKA_EVENT_CHARGE_CHANGED,  AKA_EVENT_KEY,
    AKA_EVENT_LOCKED_KEY,      AKA_EVENT_LOCK_CHANGED,    AKA_EVENT_PLAY_STARTED,
    AKA_EVENT_PLAY_PAUSED,     AKA_EVENT_PLAY_STOPPED,    AKA_EVENT_PLAY_TRACK_CHANGED,
    AKA_EVENT_PLAY_ERROR,      AKA_EVENT_SESSION_CHANGED, AKA_EVENT_AUDIO_FAULT,
    AKA_EVENT_SOURCE_SELECT,   AKA_EVENT_MODE_CHANGED,    AKA_EVENT_WIFI_UP,
    AKA_EVENT_WIFI_DOWN,       AKA_EVENT_TIME_SYNCED,     AKA_EVENT_SETTING_CHANGED,
};

#define ID_COUNT (sizeof(all_ids) / sizeof(all_ids[0]))

void setUp(void) {}
void tearDown(void) {}

static void test_there_are_24_distinct_ids(void)
{
    TEST_ASSERT_EQUAL_INT(24, ID_COUNT);
    TEST_ASSERT_EQUAL_INT(24, AKA_EVENT_COUNT);
    for (size_t i = 0; i < ID_COUNT; i++) {
        for (size_t j = i + 1; j < ID_COUNT; j++) {
            TEST_ASSERT_NOT_EQUAL(all_ids[i], all_ids[j]);
        }
    }
}

static void test_base_is_defined(void)
{
    TEST_ASSERT_EQUAL_STRING("AKA_EVENT", AKA_EVENT);
}

static void test_payload_structs_exist(void)
{
    const size_t sizes[] = {
        sizeof(aka_event_sd_t),         sizeof(aka_event_pwr_key_t),
        sizeof(aka_event_batt_t),       sizeof(aka_event_charge_t),
        sizeof(aka_event_key_t),        sizeof(aka_event_lock_t),
        sizeof(aka_event_play_t),       sizeof(aka_event_session_t),
        sizeof(aka_event_audio_fault_t), sizeof(aka_event_source_select_t),
        sizeof(aka_event_mode_t),       sizeof(aka_event_wifi_up_t),
        sizeof(aka_event_wifi_down_t),  sizeof(aka_event_time_t),
        sizeof(aka_event_setting_t),
    };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        TEST_ASSERT_GREATER_THAN(0, sizes[i]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_there_are_24_distinct_ids);
    RUN_TEST(test_base_is_defined);
    RUN_TEST(test_payload_structs_exist);
    return UNITY_END();
}
