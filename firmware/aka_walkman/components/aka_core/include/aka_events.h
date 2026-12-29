// Every shared event of the firmware, posted on the default event loop with
// base AKA_EVENT. Each id lists its payload struct. Post with
// esp_event_post(AKA_EVENT, id, &payload, sizeof(payload), ticks).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event_base.h"

ESP_EVENT_DECLARE_BASE(AKA_EVENT);

typedef enum {
    AKA_EVENT_SD_MOUNTED,         // aka_event_sd_t
    AKA_EVENT_SD_REMOVED,         // aka_event_sd_t
    AKA_EVENT_SD_ERROR,           // aka_event_sd_t
    AKA_EVENT_PWR_KEY_DOWN,       // aka_event_pwr_key_t
    AKA_EVENT_PWR_KEY_UP,         // aka_event_pwr_key_t
    AKA_EVENT_BATT_LOW,           // aka_event_batt_t
    AKA_EVENT_BATT_CRITICAL,      // aka_event_batt_t
    AKA_EVENT_CHARGE_CHANGED,     // aka_event_charge_t
    AKA_EVENT_KEY,                // aka_event_key_t
    AKA_EVENT_LOCKED_KEY,         // aka_event_key_t
    AKA_EVENT_LOCK_CHANGED,       // aka_event_lock_t
    AKA_EVENT_PLAY_STARTED,       // aka_event_play_t
    AKA_EVENT_PLAY_PAUSED,        // aka_event_play_t
    AKA_EVENT_PLAY_STOPPED,       // aka_event_play_t
    AKA_EVENT_PLAY_TRACK_CHANGED, // aka_event_play_t
    AKA_EVENT_PLAY_ERROR,         // aka_event_play_t
    AKA_EVENT_SESSION_CHANGED,    // aka_event_session_t
    AKA_EVENT_AUDIO_FAULT,        // aka_event_audio_fault_t
    AKA_EVENT_SOURCE_SELECT,      // aka_event_source_select_t
    AKA_EVENT_MODE_CHANGED,       // aka_event_mode_t
    AKA_EVENT_WIFI_UP,            // aka_event_wifi_up_t
    AKA_EVENT_WIFI_DOWN,          // aka_event_wifi_down_t
    AKA_EVENT_TIME_SYNCED,        // aka_event_time_t
    AKA_EVENT_SETTING_CHANGED,    // aka_event_setting_t
    AKA_EVENT_COUNT,
} aka_event_id_t;

#define AKA_EVENT_NAME_LEN 32
#define AKA_EVENT_SSID_LEN 33       // 32 characters and the terminator
#define AKA_EVENT_SETTING_KEY_LEN 16 // NVS key limit and the terminator
#define AKA_SOC_UNKNOWN (-1)

typedef struct {
    esp_err_t err; // ESP_OK for a mount, else the reason
} aka_event_sd_t;

typedef struct {
    uint32_t hold_ms; // 0 for DOWN
} aka_event_pwr_key_t;

typedef enum {
    AKA_CHARGE_UNKNOWN,
    AKA_CHARGE_DISCHARGING,
    AKA_CHARGE_CHARGING,
    AKA_CHARGE_FULL,
} aka_charge_state_t;

typedef struct {
    int8_t soc_percent; // or AKA_SOC_UNKNOWN
    uint16_t millivolts;
} aka_event_batt_t;

typedef struct {
    aka_charge_state_t state;
    int8_t soc_percent; // or AKA_SOC_UNKNOWN
} aka_event_charge_t;

// MX1 to MX4 stand for functions (play/pause, previous, next, menu/back), not
// for the switch numbers SW1 to SW4: aka_input maps each switch to its id.
typedef enum {
    AKA_KEY_MX1,
    AKA_KEY_MX2,
    AKA_KEY_MX3,
    AKA_KEY_MX4,
    AKA_KEY_SRC, // tactile button SW5
    AKA_KEY_ENC, // encoder rotation and push
} aka_key_id_t;

typedef enum {
    AKA_KEY_PRESS,
    AKA_KEY_RELEASE,
    AKA_KEY_PUSH,
    AKA_KEY_LONG,
    AKA_KEY_DOUBLE,
    AKA_KEY_REPEAT,
    AKA_KEY_ROTATE,
} aka_key_action_t;

typedef struct {
    aka_key_id_t key;
    aka_key_action_t action;
    int16_t value; // signed step count for AKA_KEY_ROTATE, else 0
} aka_event_key_t;

typedef struct {
    bool locked;
} aka_event_lock_t;

typedef struct {
    int32_t queue_index; // -1 when the track is not from the queue
    esp_err_t err;       // ESP_OK unless PLAY_ERROR
} aka_event_play_t;

typedef struct {
    char source[AKA_EVENT_NAME_LEN];
} aka_event_session_t;

typedef enum {
    AKA_AUDIO_FAULT_CLOCK_STOPPED,
    AKA_AUDIO_FAULT_UNDERRUNS,
} aka_audio_fault_t;

typedef struct {
    aka_audio_fault_t reason;
    uint32_t underruns;
} aka_event_audio_fault_t;

typedef struct {
    char mode[AKA_EVENT_NAME_LEN]; // mode name, e.g. "local" or "usb_dac"
} aka_event_source_select_t;

typedef struct {
    char old_mode[AKA_EVENT_NAME_LEN];
    char new_mode[AKA_EVENT_NAME_LEN];
} aka_event_mode_t;

typedef struct {
    char ssid[AKA_EVENT_SSID_LEN];
    uint32_t ip4; // network byte order
} aka_event_wifi_up_t;

typedef struct {
    int reason; // wifi_err_reason_t, 0 when switched off on purpose
} aka_event_wifi_down_t;

typedef struct {
    int64_t unix_seconds;
} aka_event_time_t;

typedef struct {
    char key[AKA_EVENT_SETTING_KEY_LEN];
} aka_event_setting_t;
