// Internal pieces of aka_clock. Everything but aka_clock_rtos.c,
// aka_clock_player.c and aka_clock_console.c is plain C, tested on the host; it
// reaches the rest of the firmware only through the aka_clock_port_* functions.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "aka_clock.h"
#include "aka_events.h"
#include "esp_err.h"

#define AKA_CLOCK_TAG_ALARM "alarm"
#define AKA_CLOCK_TAG_SLEEP "sleep"

#define AKA_CLOCK_RECORD_MAX 300   // of an alarm as text, with the terminator
#define AKA_CLOCK_DAYS_TEXT_MAX 32 // "sun,mon,tue,wed,thu,fri,sat"
#define AKA_CLOCK_EPOCH_MIN 1735689600 // 2025-01-01: a clock before it was never set

#define AKA_CLOCK_SOURCE_LAST "last"
#define AKA_CLOCK_SOURCE_TONE "tone" // built in, the last fallback
#define AKA_CLOCK_RADIO_PREFIX "radio:"

// ---------------- text (aka_clock_parse.c) ----------------

// "07:05" or "7:05".
bool aka_clock_parse_time(const char *text, uint8_t *hour, uint8_t *minute);
// "mon,wed", "mon-fri", "daily"; days are sun..sat.
bool aka_clock_parse_days(const char *text, uint8_t *days);
void aka_clock_format_days(uint8_t days, char *out, size_t size);
// A whole number in min..max.
bool aka_clock_parse_number(const char *text, int min, int max, int *out);
bool aka_clock_source_valid(const char *source);
// An alarm as the setting holds it. false: not a valid record; `out` is then
// an empty slot.
bool aka_clock_decode(const char *record, aka_clock_alarm_t *out);
// An empty slot gives an empty text. false: it does not fit.
bool aka_clock_encode(const aka_clock_alarm_t *alarm, char *out, size_t size);

// ---------------- calendar (aka_clock_time.c) ----------------

// The first time after `now` at which the alarm is due, in local time (TZ).
// 0 if it has no days.
time_t aka_clock_next_after(const aka_clock_alarm_t *alarm, time_t now);
bool aka_clock_time_set(time_t now);

// ---------------- the engine (aka_clock_core.c and its parts) ----------------

// Behind one lock of the caller: nothing here is safe to run twice at a time.
void aka_clock_core_reset(void);
// A few times a second.
void aka_clock_core_tick(void);
// The alarms or the time zone have changed.
void aka_clock_core_changed(void);
void aka_clock_core_synced(void);
// A key, locked or not.
void aka_clock_core_key(const aka_event_key_t *key);
void aka_clock_core_track_changed(void);
aka_clock_status_t aka_clock_core_status(void);
void aka_clock_core_request_sync(void);
// Whether an alarm makes sound or is about to.
bool aka_clock_core_ringing(void);

esp_err_t aka_clock_core_sleep_minutes(uint32_t minutes);
esp_err_t aka_clock_core_sleep_track(void);
void aka_clock_core_sleep_cancel(void);
void aka_clock_core_sleep_line(char *out, size_t size);
void aka_clock_core_snooze(void);
void aka_clock_core_stop(void);

// ---------------- what the engine asks for ----------------

typedef enum {
    AKA_CLOCK_STOPPED,
    AKA_CLOCK_PAUSED,
    AKA_CLOCK_PLAYING,
} aka_clock_play_state_t;

// Of whatever plays now: the active session.
typedef struct {
    aka_clock_play_state_t state;
    uint32_t position_ms;
    uint32_t duration_ms; // 0 if unknown
} aka_clock_player_t;

#define AKA_CLOCK_PLUG_UNKNOWN (-1)

uint64_t aka_clock_port_now_ms(void); // never wraps, runs on in light sleep
time_t aka_clock_port_time(void);
bool aka_clock_port_alarm(size_t index, aka_clock_alarm_t *out);
bool aka_clock_port_sleep_power_off(void); // the setting
int aka_clock_port_volume(void);
bool aka_clock_port_set_volume(int volume);
int aka_clock_port_start_volume(void); // the safe level after a plug-in
// 1: headphones in, 0: none, AKA_CLOCK_PLUG_UNKNOWN: the DAC cannot say.
int aka_clock_port_headphones(void);
void aka_clock_port_player(aka_clock_player_t *out);
uint64_t aka_clock_port_frames(void); // put out so far
bool aka_clock_port_pause(void);      // whoever plays; false: it cannot be paused
// Ends the player's and the radio's sound. `leave`: no other source follows, so
// radio mode is left too.
void aka_clock_port_silence(bool leave);
// Whether that source can be started in the current mode; asks for the switch.
bool aka_clock_port_ready(const char *source);
void aka_clock_port_dac_up(void);
esp_err_t aka_clock_port_start(const char *source);
void aka_clock_port_hold_awake(bool on);
void aka_clock_port_wifi(bool on);
void aka_clock_port_power_off(void);
void aka_clock_port_toast(const char *text);
void aka_clock_port_show_ring(bool shown);
