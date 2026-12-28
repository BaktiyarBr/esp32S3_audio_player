// The engine's state, shared between aka_clock_core.c, aka_clock_ring.c and
// aka_clock_sleep.c. One owner at a time: whoever holds the caller's lock.
#pragma once

#include "aka_clock_priv.h"

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define AKA_CLOCK_PSRAM EXT_RAM_BSS_ATTR
#else
#define AKA_CLOCK_PSRAM
#endif

#define MS_PER_S 1000u
#define MS_PER_MIN 60000u

typedef enum {
    AKA_CLOCK_ATTEMPT_CHOSEN, // the alarm's source
    AKA_CLOCK_ATTEMPT_LAST,   // the last local track
    AKA_CLOCK_ATTEMPT_TONE,
} aka_clock_attempt_t;

typedef struct {
    aka_clock_ring_t phase;
    aka_clock_alarm_t alarm;
    aka_clock_attempt_t attempt;
    bool started; // the attempt's source was asked to play
    bool heard;   // and gave sound
    uint64_t fired_ms;
    uint64_t stage_ms; // the attempt began
    uint64_t start_ms; // its source was started
    uint64_t sound_ms; // frames went out last
    uint64_t frames;   // as last seen
    uint64_t snooze_until_ms;
    bool fading;
    uint64_t fade_ms; // the fade-in began
    int fade_step;
    int level;  // the volume this alarm has set
    bool owned; // and it is in force: a change is somebody else's
    int target; // where the fade ends
    int before; // the volume to go back to
    bool new_plug;        // headphones went in while it rang
    int plug;             // as last seen: 1, 0 or unknown
    uint64_t absent_ms;   // since when none were in
    bool absent;
    bool pulled; // the plug was out while it sounded
} aka_clock_ring_state_t;

typedef struct {
    aka_clock_sleep_t mode;
    uint64_t end_ms;
    time_t end_wall;
    bool fading;
    int from;  // the volume the fade began at
    int level; // the volume the fade has set
    uint32_t track_left_ms;
    uint32_t shown_min;
} aka_clock_sleep_state_t;

typedef struct {
    aka_clock_alarm_t alarms[AKA_CLOCK_ALARMS];
    time_t next_at[AKA_CLOCK_ALARMS]; // 0: not armed
    bool reload;
    time_t wall;      // as of the last tick
    uint64_t wall_ms; // and when that was
    // the clock from the network
    bool syncing;
    bool sync_asked; // wanted now, whatever the age of the clock
    bool synced;     // since the boot
    bool any_on;
    uint64_t synced_ms;
    uint64_t sync_deadline_ms;
    uint64_t next_sync_ms;

    aka_clock_ring_state_t ring;
    aka_clock_sleep_state_t sleep;

    // The volume to put back once the sound has stopped.
    bool restore;
    uint64_t restore_ms;
    int restore_expect; // only if it is still this
    int restore_to;
    bool restore_when_quiet; // not while something still plays
    bool power_off; // the sleep timer's, after the restore
    uint64_t power_off_ms;

    bool awake; // held
} aka_clock_state_t;

extern aka_clock_state_t aka_clock_state;

// aka_clock_core.c
// Puts `volume` back `after_ms` from now, unless it was changed meanwhile.
void aka_clock_restore_later(int volume, uint32_t after_ms);
// Puts it back now, if that was still to come. Returns the volume in force.
int aka_clock_restore_now(void);
int aka_clock_restore_take(void);
void aka_clock_sleep_give_way(void);

// aka_clock_ring.c
// `now` is the running tick's: a later look at the clock would be ahead of what
// the tick measures with.
void aka_clock_ring_fire(const aka_clock_alarm_t *alarm, uint64_t now);
void aka_clock_ring_tick(uint64_t now);
void aka_clock_ring_key(const aka_event_key_t *key);
// Ends an alarm; `why` is for the log.
void aka_clock_ring_end(const char *why);

// aka_clock_sleep.c
void aka_clock_sleep_tick(uint64_t now);
