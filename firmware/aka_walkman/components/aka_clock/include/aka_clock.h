// The sleep timer and the alarm clock. A component that shows or changes them
// lists aka_clock in its PRIV_REQUIRES.
//
// The alarms are the settings alarm1..alarm3 and the time zone is the setting
// tz (a POSIX string). An alarm needs a clock: it works while the player is on,
// paused or in light sleep, not after a power-off.
//
// Calls may come from any task but the player's and the event loop's, with a
// stack of 4 KB or more. A call may wait a few seconds while an alarm starts;
// aka_clock_status() never waits.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"

#define AKA_CLOCK_ALARMS 3
#define AKA_CLOCK_SOURCE_MAX 256 // with the terminator
#define AKA_CLOCK_SLEEP_MAX_MIN 180
#define AKA_CLOCK_SNOOZE_MIN 9
#define AKA_CLOCK_RING_MAX_MIN 60
#define AKA_CLOCK_ALL_DAYS 0x7Fu // bit n: day n of the week, 0 is Sunday

// `source`: "last", "radio:<station name or number>", or a path under /sdcard
// to a file, a folder or an m3u playlist.
typedef struct {
    bool used; // the slot holds an alarm
    bool on;
    uint8_t hour;
    uint8_t minute;
    uint8_t days;
    uint8_t volume; // 1..100, as aka_dsp
    char source[AKA_CLOCK_SOURCE_MAX];
} aka_clock_alarm_t;

typedef enum {
    AKA_CLOCK_RING_OFF,
    AKA_CLOCK_RING_STARTING, // the source is being started
    AKA_CLOCK_RING_ON,
    AKA_CLOCK_RING_SNOOZED,
} aka_clock_ring_t;

typedef enum {
    AKA_CLOCK_SLEEP_OFF,
    AKA_CLOCK_SLEEP_TIMED,
    AKA_CLOCK_SLEEP_TRACK, // at the end of the track
} aka_clock_sleep_t;

typedef struct {
    aka_clock_ring_t ring;
    uint8_t ring_hour, ring_minute; // of the alarm that rings or is snoozed
    uint32_t snooze_left_s;
    aka_clock_sleep_t sleep;
    uint32_t sleep_left_s; // of a timed sleep
    bool time_set;
    bool syncing; // the clock is being fetched
    time_t next_alarm; // 0: none
} aka_clock_status_t;

aka_clock_status_t aka_clock_status(void);

// ESP_ERR_INVALID_ARG: no such slot. An empty slot has `used` false.
esp_err_t aka_clock_alarm_get(size_t index, aka_clock_alarm_t *out);
// ESP_ERR_INVALID_STATE: the time is not set (it is then fetched, so that a
// later try may work). ESP_ERR_INVALID_ARG: a value out of range. An alarm that
// is switched off may be stored without the time.
esp_err_t aka_clock_alarm_set(size_t index, const aka_clock_alarm_t *alarm);

// 1..180 minutes. ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE while an alarm
// rings.
esp_err_t aka_clock_sleep_minutes(uint32_t minutes);
// ESP_ERR_INVALID_STATE: nothing plays. ESP_ERR_NOT_SUPPORTED: what plays has
// no end.
esp_err_t aka_clock_sleep_track(void);
void aka_clock_sleep_cancel(void);
// "sleep: stops at ..." or "sleep: off".
void aka_clock_sleep_line(char *out, size_t size);

// Of the alarm that rings or is snoozed; nothing otherwise.
void aka_clock_snooze(void);
void aka_clock_stop(void);

// `fn` is called in the clock task when something of the status has changed,
// the remaining minutes of a sleep timer too. One listener.
void aka_clock_set_listener(void (*fn)(void));
